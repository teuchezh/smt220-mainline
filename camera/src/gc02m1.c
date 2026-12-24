// SPDX-License-Identifier: GPL-2.0
/*
 * Driver for GalaxyCore GC02M1 image sensor (SM-T220 front camera).
 *
 * Register tables come from the vendor GPL kernel (gc02m1sub_cxt_mipi_raw).
 * Power, MCLK and reset are controlled by the gta7-camera-probe driver, so
 * this driver only talks I2C and does not request supplies, clocks or GPIOs.
 * The sensor uses 8-bit register addresses with a page select register (0xfe).
 */
#include <linux/array_size.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/types.h>

#include <media/v4l2-async.h>
#include <media/v4l2-cci.h>
#include <media/v4l2-subdev.h>

#define GC02M1_REG_CHIP_ID_H	CCI_REG8(0xf0)
#define GC02M1_REG_CHIP_ID_L	CCI_REG8(0xf1)
#define GC02M1_CHIP_ID		0x02e0
#define GC02M1_PAGE_REG		CCI_REG8(0xfe)
#define GC02M1_STREAM_REG	CCI_REG8(0x3e)
#define GC02M1_STREAM_ON	0x90

#define GC02M1_NATIVE_WIDTH	1600
#define GC02M1_NATIVE_HEIGHT	1200
#define GC02M1_MBUS_CODE	MEDIA_BUS_FMT_SRGGB10_1X10

#define to_gc02m1(sd) container_of(sd, struct gc02m1, sd)

struct gc02m1 {
	struct device *dev;
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct regmap *regmap;
	struct mutex lock;
};

static const struct cci_reg_sequence gc02m1_init_regs[] = {
	{ CCI_REG8(0xfc), 0x01 }, { CCI_REG8(0xf4), 0x41 }, { CCI_REG8(0xf5), 0xc0 }, { CCI_REG8(0xf6), 0x44 }, { CCI_REG8(0xf8), 0x3c }, { CCI_REG8(0xf9), 0x82 },
	{ CCI_REG8(0xfa), 0x00 }, { CCI_REG8(0xfd), 0x80 }, { CCI_REG8(0xfc), 0x81 }, { CCI_REG8(0xfe), 0x03 }, { CCI_REG8(0x01), 0x0b }, { CCI_REG8(0xf7), 0x01 },
	{ CCI_REG8(0xfc), 0x80 }, { CCI_REG8(0xfc), 0x80 }, { CCI_REG8(0xfc), 0x80 }, { CCI_REG8(0xfc), 0x8e }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0x87), 0x09 },
	{ CCI_REG8(0xee), 0x72 }, { CCI_REG8(0xfe), 0x01 }, { CCI_REG8(0x8c), 0x90 }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0x90), 0x00 }, { CCI_REG8(0x03), 0x04 },
	{ CCI_REG8(0x04), 0xa1 }, { CCI_REG8(0x41), 0x05 }, { CCI_REG8(0x42), 0x1a }, { CCI_REG8(0x05), 0x04 }, { CCI_REG8(0x06), 0x74 }, { CCI_REG8(0x07), 0x00 },
	{ CCI_REG8(0x08), 0x3e }, { CCI_REG8(0x9d), 0x3e }, { CCI_REG8(0x09), 0x00 }, { CCI_REG8(0x0a), 0x02 }, { CCI_REG8(0x0d), 0x04 }, { CCI_REG8(0x0e), 0xbc },
	{ CCI_REG8(0x17), 0x80 }, { CCI_REG8(0x19), 0x04 }, { CCI_REG8(0x24), 0x00 }, { CCI_REG8(0x56), 0x20 }, { CCI_REG8(0x5b), 0x00 }, { CCI_REG8(0x5e), 0x01 },
	{ CCI_REG8(0x21), 0x40 }, { CCI_REG8(0x29), 0x44 }, { CCI_REG8(0x44), 0x22 }, { CCI_REG8(0x4b), 0x11 }, { CCI_REG8(0x55), 0x1c }, { CCI_REG8(0xcc), 0x01 },
	{ CCI_REG8(0x1a), 0x04 }, { CCI_REG8(0x1f), 0x11 }, { CCI_REG8(0x27), 0x30 }, { CCI_REG8(0x2b), 0x00 }, { CCI_REG8(0x33), 0x00 }, { CCI_REG8(0x53), 0x90 },
	{ CCI_REG8(0xe6), 0x50 }, { CCI_REG8(0x39), 0x07 }, { CCI_REG8(0x43), 0x04 }, { CCI_REG8(0x46), 0x2a }, { CCI_REG8(0x7c), 0xa0 }, { CCI_REG8(0xd0), 0xbe },
	{ CCI_REG8(0xd1), 0x60 }, { CCI_REG8(0xd2), 0x40 }, { CCI_REG8(0xd3), 0xf3 }, { CCI_REG8(0xde), 0x1d }, { CCI_REG8(0xcd), 0x05 }, { CCI_REG8(0xce), 0x6f },
	{ CCI_REG8(0xfc), 0x88 }, { CCI_REG8(0xfe), 0x10 }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0xfc), 0x8e }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0xfe), 0x00 },
	{ CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0xfc), 0x88 }, { CCI_REG8(0xfe), 0x10 }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0xfc), 0x8e },
	{ CCI_REG8(0xfe), 0x04 }, { CCI_REG8(0xe0), 0x01 }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0xfe), 0x01 }, { CCI_REG8(0x53), 0x44 }, { CCI_REG8(0x87), 0x53 },
	{ CCI_REG8(0x89), 0x03 }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0xb0), 0x74 }, { CCI_REG8(0xb1), 0x04 }, { CCI_REG8(0xb2), 0x00 }, { CCI_REG8(0xb6), 0x00 },
	{ CCI_REG8(0xfe), 0x04 }, { CCI_REG8(0xd8), 0x00 }, { CCI_REG8(0xc0), 0x40 }, { CCI_REG8(0xc0), 0x00 }, { CCI_REG8(0xc0), 0x00 }, { CCI_REG8(0xc0), 0x00 },
	{ CCI_REG8(0xc0), 0x60 }, { CCI_REG8(0xc0), 0x00 }, { CCI_REG8(0xc0), 0xc0 }, { CCI_REG8(0xc0), 0x2a }, { CCI_REG8(0xc0), 0x80 }, { CCI_REG8(0xc0), 0x00 },
	{ CCI_REG8(0xc0), 0x00 }, { CCI_REG8(0xc0), 0x40 }, { CCI_REG8(0xc0), 0xa0 }, { CCI_REG8(0xc0), 0x00 }, { CCI_REG8(0xc0), 0x90 }, { CCI_REG8(0xc0), 0x19 },
	{ CCI_REG8(0xc0), 0xc0 }, { CCI_REG8(0xc0), 0x00 }, { CCI_REG8(0xc0), 0xd0 }, { CCI_REG8(0xc0), 0x2f }, { CCI_REG8(0xc0), 0xe0 }, { CCI_REG8(0xc0), 0x00 },
	{ CCI_REG8(0xc0), 0x90 }, { CCI_REG8(0xc0), 0x39 }, { CCI_REG8(0xc0), 0x00 }, { CCI_REG8(0xc0), 0x01 }, { CCI_REG8(0xc0), 0x20 }, { CCI_REG8(0xc0), 0x04 },
	{ CCI_REG8(0xc0), 0x20 }, { CCI_REG8(0xc0), 0x01 }, { CCI_REG8(0xc0), 0xe0 }, { CCI_REG8(0xc0), 0x0f }, { CCI_REG8(0xc0), 0x40 }, { CCI_REG8(0xc0), 0x01 },
	{ CCI_REG8(0xc0), 0xe0 }, { CCI_REG8(0xc0), 0x1a }, { CCI_REG8(0xc0), 0x60 }, { CCI_REG8(0xc0), 0x01 }, { CCI_REG8(0xc0), 0x20 }, { CCI_REG8(0xc0), 0x25 },
	{ CCI_REG8(0xc0), 0x80 }, { CCI_REG8(0xc0), 0x01 }, { CCI_REG8(0xc0), 0xa0 }, { CCI_REG8(0xc0), 0x2c }, { CCI_REG8(0xc0), 0xa0 }, { CCI_REG8(0xc0), 0x01 },
	{ CCI_REG8(0xc0), 0xe0 }, { CCI_REG8(0xc0), 0x32 }, { CCI_REG8(0xc0), 0xc0 }, { CCI_REG8(0xc0), 0x01 }, { CCI_REG8(0xc0), 0x20 }, { CCI_REG8(0xc0), 0x38 },
	{ CCI_REG8(0xc0), 0xe0 }, { CCI_REG8(0xc0), 0x01 }, { CCI_REG8(0xc0), 0x60 }, { CCI_REG8(0xc0), 0x3c }, { CCI_REG8(0xc0), 0x00 }, { CCI_REG8(0xc0), 0x02 },
	{ CCI_REG8(0xc0), 0xa0 }, { CCI_REG8(0xc0), 0x40 }, { CCI_REG8(0xc0), 0x80 }, { CCI_REG8(0xc0), 0x02 }, { CCI_REG8(0xc0), 0x18 }, { CCI_REG8(0xc0), 0x5c },
	{ CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0x9f), 0x10 }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0x26), 0x20 }, { CCI_REG8(0xfe), 0x01 }, { CCI_REG8(0x40), 0x22 },
	{ CCI_REG8(0x46), 0x7f }, { CCI_REG8(0x49), 0x0f }, { CCI_REG8(0x4a), 0xf0 }, { CCI_REG8(0xfe), 0x04 }, { CCI_REG8(0x14), 0x80 }, { CCI_REG8(0x15), 0x80 },
	{ CCI_REG8(0x16), 0x80 }, { CCI_REG8(0x17), 0x80 }, { CCI_REG8(0xfe), 0x01 }, { CCI_REG8(0x41), 0x20 }, { CCI_REG8(0x4c), 0x00 }, { CCI_REG8(0x4d), 0x0c },
	{ CCI_REG8(0x44), 0x08 }, { CCI_REG8(0x48), 0x03 }, { CCI_REG8(0xfe), 0x01 }, { CCI_REG8(0x90), 0x01 }, { CCI_REG8(0x91), 0x00 }, { CCI_REG8(0x92), 0x06 },
	{ CCI_REG8(0x93), 0x00 }, { CCI_REG8(0x94), 0x06 }, { CCI_REG8(0x95), 0x04 }, { CCI_REG8(0x96), 0xb0 }, { CCI_REG8(0x97), 0x06 }, { CCI_REG8(0x98), 0x40 },
	{ CCI_REG8(0xfe), 0x03 }, { CCI_REG8(0x01), 0x23 }, { CCI_REG8(0x03), 0xce }, { CCI_REG8(0x04), 0x48 }, { CCI_REG8(0x15), 0x00 }, { CCI_REG8(0x21), 0x10 },
	{ CCI_REG8(0x22), 0x06 }, { CCI_REG8(0x23), 0x20 }, { CCI_REG8(0x25), 0x20 }, { CCI_REG8(0x26), 0x08 }, { CCI_REG8(0x29), 0x06 }, { CCI_REG8(0x2a), 0x0a },
	{ CCI_REG8(0x2b), 0x08 }, { CCI_REG8(0xfe), 0x01 }, { CCI_REG8(0x8c), 0x10 }, { CCI_REG8(0xfe), 0x00 }, { CCI_REG8(0x3e), 0x00 },

};

static const struct cci_reg_sequence gc02m1_mode_1600x1200[] = {
	{ CCI_REG8(0xfe), 0x00 },
	{ CCI_REG8(0x3e), 0x90 },
};

static int gc02m1_enum_mbus_code(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state,
				 struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->pad != 0 || code->index > 0)
		return -EINVAL;

	code->code = GC02M1_MBUS_CODE;
	return 0;
}

static int gc02m1_enum_frame_size(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *state,
				  struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->code != GC02M1_MBUS_CODE || fse->index > 0)
		return -EINVAL;

	fse->min_width = GC02M1_NATIVE_WIDTH;
	fse->max_width = GC02M1_NATIVE_WIDTH;
	fse->min_height = GC02M1_NATIVE_HEIGHT;
	fse->max_height = GC02M1_NATIVE_HEIGHT;

	return 0;
}

static int gc02m1_set_format(struct v4l2_subdev *sd,
			     struct v4l2_subdev_state *state,
			     struct v4l2_subdev_format *fmt)
{
	struct v4l2_mbus_framefmt *mbus_fmt;

	if (fmt->pad != 0)
		return -EINVAL;

	fmt->format.width = GC02M1_NATIVE_WIDTH;
	fmt->format.height = GC02M1_NATIVE_HEIGHT;
	fmt->format.code = GC02M1_MBUS_CODE;
	fmt->format.field = V4L2_FIELD_NONE;
	fmt->format.colorspace = V4L2_COLORSPACE_RAW;
	fmt->format.ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	fmt->format.quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->format.xfer_func = V4L2_XFER_FUNC_NONE;

	mbus_fmt = v4l2_subdev_state_get_format(state, 0);
	*mbus_fmt = fmt->format;

	return 0;
}

static int gc02m1_init_state(struct v4l2_subdev *sd,
			     struct v4l2_subdev_state *state)
{
	struct v4l2_subdev_format fmt = {
		.which = V4L2_SUBDEV_FORMAT_TRY,
		.pad = 0,
		.format = {
			.code = GC02M1_MBUS_CODE,
			.width = GC02M1_NATIVE_WIDTH,
			.height = GC02M1_NATIVE_HEIGHT,
		},
	};

	return gc02m1_set_format(sd, state, &fmt);
}

static int gc02m1_read_id(struct gc02m1 *s)
{
	u64 hi, lo;
	int ret;

	ret = cci_read(s->regmap, GC02M1_REG_CHIP_ID_H, &hi, NULL);
	if (ret)
		return ret;
	ret = cci_read(s->regmap, GC02M1_REG_CHIP_ID_L, &lo, NULL);
	if (ret)
		return ret;
	return ((int)hi << 8) | (int)lo;
}

static int gc02m1_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct gc02m1 *s = to_gc02m1(sd);
	int id, ret;

	if (!enable) {
		ret = cci_write(s->regmap, GC02M1_PAGE_REG, 0x00, NULL);
		if (!ret)
			ret = cci_write(s->regmap, GC02M1_STREAM_REG, 0x00,
					NULL);
		if (ret)
			dev_err(s->dev, "stream off failed: %d\n", ret);
		else
			dev_info(s->dev, "stream off\n");
		return ret;
	}

	id = gc02m1_read_id(s);
	if (id < 0) {
		dev_err(s->dev, "chip id read failed: %d (sensor powered?)\n",
			id);
		return id;
	}

	if (id != GC02M1_CHIP_ID) {
		dev_err(s->dev, "chip id mismatch: 0x%04x != 0x%04x\n",
			id, GC02M1_CHIP_ID);
		return -ENXIO;
	}

	dev_info(s->dev, "GC02M1 id 0x%04x, initialising\n", id);

	ret = cci_multi_reg_write(s->regmap, gc02m1_init_regs,
				  ARRAY_SIZE(gc02m1_init_regs), NULL);
	if (ret)
		goto err;

	ret = cci_multi_reg_write(s->regmap, gc02m1_mode_1600x1200,
				  ARRAY_SIZE(gc02m1_mode_1600x1200), NULL);
	if (ret)
		goto err;

	dev_info(s->dev, "stream on: 1600x1200 SRGGB10, 1 lane\n");
	return 0;

err:
	dev_err(s->dev, "sensor init failed: %d\n", ret);
	return ret;
}

static const struct v4l2_subdev_video_ops gc02m1_video_ops = {
	.s_stream = gc02m1_s_stream,
};

static const struct v4l2_subdev_pad_ops gc02m1_pad_ops = {
	.enum_mbus_code = gc02m1_enum_mbus_code,
	.enum_frame_size = gc02m1_enum_frame_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = gc02m1_set_format,
};

static const struct v4l2_subdev_ops gc02m1_subdev_ops = {
	.video = &gc02m1_video_ops,
	.pad = &gc02m1_pad_ops,
};

static const struct v4l2_subdev_internal_ops gc02m1_internal_ops = {
	.init_state = gc02m1_init_state,
};

static int gc02m1_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct gc02m1 *s;
	int ret;

	s = devm_kzalloc(dev, sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;

	s->dev = dev;
	mutex_init(&s->lock);

	s->regmap = devm_cci_regmap_init_i2c(client, 8);
	if (IS_ERR(s->regmap))
		return dev_err_probe(dev, PTR_ERR(s->regmap),
				     "failed to init CCI\n");

	v4l2_i2c_subdev_init(&s->sd, client, &gc02m1_subdev_ops);
	s->sd.internal_ops = &gc02m1_internal_ops;
	s->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	s->sd.dev = dev;
	s->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	s->pad.flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&s->sd.entity, 1, &s->pad);
	if (ret) {
		dev_err_probe(dev, ret, "failed to init media entity\n");
		return ret;
	}

	s->sd.state_lock = &s->lock;
	ret = v4l2_subdev_init_finalize(&s->sd);
	if (ret) {
		dev_err_probe(dev, ret, "v4l2 subdev init failed\n");
		goto err_entity;
	}

	ret = v4l2_async_register_subdev_sensor(&s->sd);
	if (ret) {
		dev_err_probe(dev, ret, "failed to register sensor subdev\n");
		goto err_subdev;
	}

	dev_info(dev, "GC02M1 subdev registered (I2C 0x%02x)\n", client->addr);

	return 0;

err_subdev:
	v4l2_subdev_cleanup(&s->sd);
err_entity:
	media_entity_cleanup(&s->sd.entity);
	return ret;
}

static void gc02m1_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
}

static const struct of_device_id gc02m1_of_match[] = {
	{ .compatible = "galaxycore,gc02m1" },
	{ }
};
MODULE_DEVICE_TABLE(of, gc02m1_of_match);

static const struct i2c_device_id gc02m1_id[] = {
	{ "gc02m1" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, gc02m1_id);

static struct i2c_driver gc02m1_i2c_driver = {
	.driver = {
		.name = "gc02m1",
		.of_match_table = gc02m1_of_match,
	},
	.probe = gc02m1_probe,
	.remove = gc02m1_remove,
	.id_table = gc02m1_id,
};
module_i2c_driver(gc02m1_i2c_driver);

MODULE_DESCRIPTION("GalaxyCore GC02M1 camera sensor driver");
MODULE_LICENSE("GPL");
