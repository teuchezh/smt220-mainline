// SPDX-License-Identifier: GPL-2.0
/*
 * Driver for GalaxyCore GC8054 image sensor (SM-T220 rear camera).
 *
 * Register tables come from the vendor GPL kernel (gc8054_hlt / gc8054_cxt,
 * which are identical apart from names). Bring-up: power, MCLK and reset are
 * controlled by the gta7-camera-probe driver for now, so this driver only
 * talks I2C and does not request supplies, clocks or GPIOs.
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

#define GC8054_REG_CHIP_ID		CCI_REG16(0x03f0)
#define GC8054_CHIP_ID			0x8054
#define GC8054_STREAM_REG		CCI_REG8(0x0102)
#define GC8054_STREAM_ON		0x09

#define GC8054_NATIVE_WIDTH		3264
#define GC8054_NATIVE_HEIGHT		2448
#define GC8054_MBUS_CODE		MEDIA_BUS_FMT_SGRBG10_1X10

struct gc8054 {
	struct device *dev;
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct regmap *regmap;
	struct mutex lock;
};

static const struct cci_reg_sequence gc8054_init_regs[] = {
	{ CCI_REG8(0x031c), 0x60 },
	{ CCI_REG8(0x0320), 0xbb },
	{ CCI_REG8(0x0337), 0x05 },
	{ CCI_REG8(0x0335), 0x51 },
	{ CCI_REG8(0x0336), 0x8c },
	{ CCI_REG8(0x031a), 0x00 },
	{ CCI_REG8(0x0321), 0x10 },
	{ CCI_REG8(0x0327), 0x05 },
	{ CCI_REG8(0x0325), 0x41 },
	{ CCI_REG8(0x0326), 0x54 },
	{ CCI_REG8(0x0314), 0x01 },
	{ CCI_REG8(0x0315), 0xe9 },
	{ CCI_REG8(0x0317), 0x00 },
	{ CCI_REG8(0x0115), 0x30 },
	{ CCI_REG8(0x0180), 0x67 },
	{ CCI_REG8(0x0334), 0x40 },
	{ CCI_REG8(0x0324), 0x44 },
	{ CCI_REG8(0x031c), 0x00 },
	{ CCI_REG8(0x031c), 0x9f },
	{ CCI_REG8(0x0288), 0x03 },
	{ CCI_REG8(0x0084), 0x30 },
	{ CCI_REG8(0x0265), 0x00 },
	{ CCI_REG8(0x04e0), 0x01 },
	{ CCI_REG8(0x0100), 0x01 },
	{ CCI_REG8(0x0101), 0x00 },
	{ CCI_REG8(0x0342), 0x05 },
	{ CCI_REG8(0x0343), 0x20 },
	{ CCI_REG8(0x0344), 0x00 },
	{ CCI_REG8(0x0345), 0x06 },
	{ CCI_REG8(0x0346), 0x00 },
	{ CCI_REG8(0x0347), 0x04 },
	{ CCI_REG8(0x0348), 0x0c },
	{ CCI_REG8(0x0349), 0xd0 },
	{ CCI_REG8(0x034a), 0x09 },
	{ CCI_REG8(0x034b), 0x9c },
	{ CCI_REG8(0x0257), 0x06 },
	{ CCI_REG8(0x0290), 0x00 },
	{ CCI_REG8(0x0291), 0x00 },
	{ CCI_REG8(0x0292), 0x28 },
	{ CCI_REG8(0x0295), 0x10 },
	{ CCI_REG8(0x0213), 0x12 },
	{ CCI_REG8(0x02a9), 0x18 },
	{ CCI_REG8(0x0221), 0x22 },
	{ CCI_REG8(0x028b), 0x18 },
	{ CCI_REG8(0x028c), 0x18 },
	{ CCI_REG8(0x0229), 0x64 },
	{ CCI_REG8(0x024b), 0x16 },
	{ CCI_REG8(0x0255), 0x21 },
	{ CCI_REG8(0x0280), 0x38 },
	{ CCI_REG8(0x0500), 0x18 },
	{ CCI_REG8(0x0501), 0xd0 },
	{ CCI_REG8(0x0502), 0x15 },
	{ CCI_REG8(0x0211), 0x02 },
	{ CCI_REG8(0x0216), 0x06 },
	{ CCI_REG8(0x0219), 0x08 },
	{ CCI_REG8(0x021a), 0x04 },
	{ CCI_REG8(0x021f), 0x10 },
	{ CCI_REG8(0x0224), 0x00 },
	{ CCI_REG8(0x0234), 0x00 },
	{ CCI_REG8(0x0220), 0x15 },
	{ CCI_REG8(0x024a), 0x02 },
	{ CCI_REG8(0x0281), 0x30 },
	{ CCI_REG8(0x0282), 0x13 },
	{ CCI_REG8(0x028d), 0x92 },
	{ CCI_REG8(0x028f), 0x01 },
	{ CCI_REG8(0x0390), 0x6f },
	{ CCI_REG8(0x0392), 0x5c },
	{ CCI_REG8(0x0394), 0x20 },
	{ CCI_REG8(0x039a), 0x90 },
	{ CCI_REG8(0x0506), 0x19 },
	{ CCI_REG8(0x0514), 0x00 },
	{ CCI_REG8(0x0515), 0x1c },
	{ CCI_REG8(0x031c), 0x80 },
	{ CCI_REG8(0x03fe), 0x10 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x031c), 0x9f },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x031c), 0x80 },
	{ CCI_REG8(0x03fe), 0x10 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x031c), 0x9f },
	{ CCI_REG8(0x0360), 0x01 },
	{ CCI_REG8(0x0360), 0x00 },
	{ CCI_REG8(0x0317), 0x08 },
	{ CCI_REG8(0x0a67), 0x80 },
	{ CCI_REG8(0x0313), 0x00 },
	{ CCI_REG8(0x0a54), 0x04 },
	{ CCI_REG8(0x0a65), 0x05 },
	{ CCI_REG8(0x0a68), 0x11 },
	{ CCI_REG8(0x0a59), 0x00 },
	{ CCI_REG8(0x00be), 0x00 },
	{ CCI_REG8(0x00a9), 0x01 },
	{ CCI_REG8(0x00d7), 0xd0 },
	{ CCI_REG8(0x00d8), 0x0c },
	{ CCI_REG8(0x009c), 0x09 },
	{ CCI_REG8(0x009d), 0x9c },
	{ CCI_REG8(0x009e), 0x0c },
	{ CCI_REG8(0x009f), 0xd0 },
	{ CCI_REG8(0x0a82), 0x00 },
	{ CCI_REG8(0x0a83), 0x88 },
	{ CCI_REG8(0x0a84), 0x10 },
	{ CCI_REG8(0x0a85), 0x10 },
	{ CCI_REG8(0x0a88), 0x0a },
	{ CCI_REG8(0x0a89), 0x0d },
	{ CCI_REG8(0x0a8a), 0x20 },
	{ CCI_REG8(0x0a71), 0x52 },
	{ CCI_REG8(0x0a72), 0x12 },
	{ CCI_REG8(0x0a73), 0x60 },
	{ CCI_REG8(0x0a75), 0x41 },
	{ CCI_REG8(0x0a70), 0x07 },
	{ CCI_REG8(0x0313), 0x80 },
	{ CCI_REG8(0x0080), 0xd0 },
	{ CCI_REG8(0x0087), 0x51 },
	{ CCI_REG8(0x0089), 0x03 },
	{ CCI_REG8(0x0096), 0x82 },
	{ CCI_REG8(0x0040), 0x22 },
	{ CCI_REG8(0x0041), 0x20 },
	{ CCI_REG8(0x0043), 0x05 },
	{ CCI_REG8(0x0044), 0x00 },
	{ CCI_REG8(0x0046), 0x08 },
	{ CCI_REG8(0x0048), 0x01 },
	{ CCI_REG8(0x0049), 0xf0 },
	{ CCI_REG8(0x004a), 0x0f },
	{ CCI_REG8(0x004c), 0x0f },
	{ CCI_REG8(0x004d), 0x00 },
	{ CCI_REG8(0x0414), 0x80 },
	{ CCI_REG8(0x0415), 0x80 },
	{ CCI_REG8(0x0416), 0x80 },
	{ CCI_REG8(0x0417), 0x80 },
	{ CCI_REG8(0x009a), 0x40 },
	{ CCI_REG8(0x00c0), 0x80 },
	{ CCI_REG8(0x00c1), 0x80 },
	{ CCI_REG8(0x00c2), 0x02 },
	{ CCI_REG8(0x0470), 0x04 },
	{ CCI_REG8(0x0471), 0x1c },
	{ CCI_REG8(0x0472), 0x14 },
	{ CCI_REG8(0x0473), 0x12 },
	{ CCI_REG8(0x0474), 0x1a },
	{ CCI_REG8(0x0475), 0x1a },
	{ CCI_REG8(0x0476), 0x18 },
	{ CCI_REG8(0x0477), 0x16 },
	{ CCI_REG8(0x0480), 0x03 },
	{ CCI_REG8(0x0481), 0x03 },
	{ CCI_REG8(0x0482), 0x03 },
	{ CCI_REG8(0x0483), 0x03 },
	{ CCI_REG8(0x0484), 0x04 },
	{ CCI_REG8(0x0485), 0x04 },
	{ CCI_REG8(0x0486), 0x04 },
	{ CCI_REG8(0x0487), 0x04 },
	{ CCI_REG8(0x0478), 0x04 },
	{ CCI_REG8(0x0479), 0x10 },
	{ CCI_REG8(0x047a), 0x26 },
	{ CCI_REG8(0x047b), 0x38 },
	{ CCI_REG8(0x047c), 0x10 },
	{ CCI_REG8(0x047d), 0x20 },
	{ CCI_REG8(0x047e), 0x30 },
	{ CCI_REG8(0x047f), 0x60 },
	{ CCI_REG8(0x0488), 0x04 },
	{ CCI_REG8(0x0489), 0x04 },
	{ CCI_REG8(0x048a), 0x04 },
	{ CCI_REG8(0x048b), 0x04 },
	{ CCI_REG8(0x048c), 0x03 },
	{ CCI_REG8(0x048d), 0x03 },
	{ CCI_REG8(0x048e), 0x03 },
	{ CCI_REG8(0x048f), 0x03 },};

static const struct cci_reg_sequence gc8054_mode_3264x2448[] = {
	{ CCI_REG8(0x031c), 0x60 },
	{ CCI_REG8(0x0320), 0xbb },
	{ CCI_REG8(0x0337), 0x05 },
	{ CCI_REG8(0x0335), 0x51 },
	{ CCI_REG8(0x0336), 0x8c },
	{ CCI_REG8(0x031a), 0x00 },
	{ CCI_REG8(0x0321), 0x10 },
	{ CCI_REG8(0x0327), 0x05 },
	{ CCI_REG8(0x0325), 0x41 },
	{ CCI_REG8(0x0326), 0x54 },
	{ CCI_REG8(0x0314), 0x01 },
	{ CCI_REG8(0x0315), 0xe9 },
	{ CCI_REG8(0x0317), 0x00 },
	{ CCI_REG8(0x0115), 0x30 },
	{ CCI_REG8(0x0180), 0x67 },
	{ CCI_REG8(0x0334), 0x40 },
	{ CCI_REG8(0x0324), 0x44 },
	{ CCI_REG8(0x031c), 0x00 },
	{ CCI_REG8(0x031c), 0x9f },
	{ CCI_REG8(0x0202), 0x09 },
	{ CCI_REG8(0x0203), 0x00 },
	{ CCI_REG8(0x0340), 0x09 },
	{ CCI_REG8(0x0341), 0xe4 },
	{ CCI_REG8(0x0342), 0x05 },
	{ CCI_REG8(0x0343), 0x20 },
	{ CCI_REG8(0x0344), 0x00 },
	{ CCI_REG8(0x0345), 0x06 },
	{ CCI_REG8(0x0346), 0x00 },
	{ CCI_REG8(0x0347), 0x04 },
	{ CCI_REG8(0x0348), 0x0c },
	{ CCI_REG8(0x0349), 0xd0 },
	{ CCI_REG8(0x034a), 0x09 },
	{ CCI_REG8(0x034b), 0x9c },
	{ CCI_REG8(0x0291), 0x00 },
	{ CCI_REG8(0x0292), 0x28 },
	{ CCI_REG8(0x0213), 0x12 },
	{ CCI_REG8(0x02a9), 0x18 },
	{ CCI_REG8(0x0221), 0x22 },
	{ CCI_REG8(0x028b), 0x18 },
	{ CCI_REG8(0x028c), 0x18 },
	{ CCI_REG8(0x0229), 0x64 },
	{ CCI_REG8(0x024b), 0x16 },
	{ CCI_REG8(0x0255), 0x21 },
	{ CCI_REG8(0x0280), 0x38 },
	{ CCI_REG8(0x021f), 0x10 },
	{ CCI_REG8(0x0224), 0x00 },
	{ CCI_REG8(0x0234), 0x00 },
	{ CCI_REG8(0x024a), 0x02 },
	{ CCI_REG8(0x0282), 0x13 },
	{ CCI_REG8(0x028d), 0x92 },
	{ CCI_REG8(0x039a), 0x90 },
	{ CCI_REG8(0x031c), 0x80 },
	{ CCI_REG8(0x03fe), 0x10 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x031c), 0x9f },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x031c), 0x80 },
	{ CCI_REG8(0x03fe), 0x10 },
	{ CCI_REG8(0x03fe), 0x00 },
	{ CCI_REG8(0x031c), 0x9f },
	{ CCI_REG8(0x00d3), 0x00 },
	{ CCI_REG8(0x00d4), 0x00 },
	{ CCI_REG8(0x00d5), 0x00 },
	{ CCI_REG8(0x00d6), 0x00 },
	{ CCI_REG8(0x05a0), 0x83 },
	{ CCI_REG8(0x05a3), 0x06 },
	{ CCI_REG8(0x05a4), 0x04 },
	{ CCI_REG8(0x0597), 0x27 },
	{ CCI_REG8(0x059a), 0x00 },
	{ CCI_REG8(0x059b), 0x00 },
	{ CCI_REG8(0x059c), 0x01 },
	{ CCI_REG8(0x05ab), 0x09 },
	{ CCI_REG8(0x05ae), 0x00 },
	{ CCI_REG8(0x05af), 0x00 },
	{ CCI_REG8(0x05ac), 0x00 },
	{ CCI_REG8(0x05ad), 0x01 },
	{ CCI_REG8(0x05b1), 0x03 },
	{ CCI_REG8(0x05b1), 0x04 },
	{ CCI_REG8(0x05b1), 0x05 },
	{ CCI_REG8(0x05b1), 0x0c },
	{ CCI_REG8(0x05b1), 0x1c },
	{ CCI_REG8(0x05b1), 0x05 },
	{ CCI_REG8(0x05b1), 0x12 },
	{ CCI_REG8(0x05b1), 0x05 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x05 },
	{ CCI_REG8(0x05b1), 0x06 },
	{ CCI_REG8(0x05b1), 0x05 },
	{ CCI_REG8(0x05b1), 0x14 },
	{ CCI_REG8(0x05b1), 0x18 },
	{ CCI_REG8(0x05b1), 0x18 },
	{ CCI_REG8(0x05b1), 0x19 },
	{ CCI_REG8(0x05b1), 0x40 },
	{ CCI_REG8(0x05b1), 0x14 },
	{ CCI_REG8(0x05b1), 0x38 },
	{ CCI_REG8(0x05b1), 0x29 },
	{ CCI_REG8(0x05b1), 0x40 },
	{ CCI_REG8(0x05b1), 0x08 },
	{ CCI_REG8(0x05b1), 0x38 },
	{ CCI_REG8(0x05b1), 0x29 },
	{ CCI_REG8(0x05b1), 0x40 },
	{ CCI_REG8(0x05b1), 0x08 },
	{ CCI_REG8(0x05b1), 0x38 },
	{ CCI_REG8(0x05b1), 0x29 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x08 },
	{ CCI_REG8(0x05b1), 0x68 },
	{ CCI_REG8(0x05b1), 0x41 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x08 },
	{ CCI_REG8(0x05b1), 0x88 },
	{ CCI_REG8(0x05b1), 0x51 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x01 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x01 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x01 },
	{ CCI_REG8(0x05b1), 0x94 },
	{ CCI_REG8(0x05b1), 0x03 },
	{ CCI_REG8(0x05b1), 0x01 },
	{ CCI_REG8(0x05b1), 0x02 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x02 },
	{ CCI_REG8(0x05b1), 0x02 },
	{ CCI_REG8(0x05b1), 0xd9 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x03 },
	{ CCI_REG8(0x05b1), 0x03 },
	{ CCI_REG8(0x05b1), 0xf8 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x04 },
	{ CCI_REG8(0x05b1), 0x05 },
	{ CCI_REG8(0x05b1), 0x9e },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x05 },
	{ CCI_REG8(0x05b1), 0x07 },
	{ CCI_REG8(0x05b1), 0xf0 },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x0c },
	{ CCI_REG8(0x05b1), 0x0b },
	{ CCI_REG8(0x05b1), 0x3d },
	{ CCI_REG8(0x05b1), 0x00 },
	{ CCI_REG8(0x05b1), 0x0d },
	{ CCI_REG8(0x05b1), 0x0f },
	{ CCI_REG8(0x05b1), 0xc6 },
	{ CCI_REG8(0x05b1), 0x09 },
	{ CCI_REG8(0x05b1), 0x6d },
	{ CCI_REG8(0x05ac), 0x01 },
	{ CCI_REG8(0x029f), 0xc4 },
	{ CCI_REG8(0x05a0), 0xc3 },
	{ CCI_REG8(0x02b0), 0x70 },
	{ CCI_REG8(0x0206), 0xc0 },
	{ CCI_REG8(0x02b3), 0x00 },
	{ CCI_REG8(0x02b4), 0x00 },
	{ CCI_REG8(0x0204), 0x04 },
	{ CCI_REG8(0x0205), 0x00 },
	{ CCI_REG8(0x0099), 0x00 },
	{ CCI_REG8(0x0351), 0x00 },
	{ CCI_REG8(0x0352), 0x06 },
	{ CCI_REG8(0x0353), 0x00 },
	{ CCI_REG8(0x0354), 0x08 },
	{ CCI_REG8(0x034c), 0x0c },
	{ CCI_REG8(0x034d), 0xc0 },
	{ CCI_REG8(0x034e), 0x09 },
	{ CCI_REG8(0x034f), 0x90 },
	{ CCI_REG8(0x0108), 0x08 },
	{ CCI_REG8(0x0112), 0x0a },
	{ CCI_REG8(0x0113), 0x0a },
	{ CCI_REG8(0x0114), 0x03 },
	{ CCI_REG8(0x0181), 0xf0 },
	{ CCI_REG8(0x0185), 0x01 },
	{ CCI_REG8(0x0188), 0x00 },
	{ CCI_REG8(0x0121), 0x05 },
	{ CCI_REG8(0x0122), 0x06 },
	{ CCI_REG8(0x0123), 0x16 },
	{ CCI_REG8(0x0124), 0x01 },
	{ CCI_REG8(0x0125), 0x0b },
	{ CCI_REG8(0x0126), 0x08 },
	{ CCI_REG8(0x0129), 0x06 },
	{ CCI_REG8(0x012a), 0x08 },
	{ CCI_REG8(0x012b), 0x08 },
	{ CCI_REG8(0x0a70), 0x11 },
	{ CCI_REG8(0x0313), 0x80 },
	{ CCI_REG8(0x0aff), 0x10 },
	{ CCI_REG8(0x0aff), 0x10 },
	{ CCI_REG8(0x0aff), 0x10 },
	{ CCI_REG8(0x0aff), 0x10 },
	{ CCI_REG8(0x0aff), 0x10 },
	{ CCI_REG8(0x0aff), 0x10 },
	{ CCI_REG8(0x0aff), 0x10 },
	{ CCI_REG8(0x0aff), 0x10 },
	{ CCI_REG8(0x0a70), 0x00 },
	{ CCI_REG8(0x00be), 0x01 },
	{ CCI_REG8(0x0317), 0x00 },
	{ CCI_REG8(0x0a67), 0x00 },
	{ CCI_REG8(0x0084), 0x10 },};

static inline struct gc8054 *to_gc8054(struct v4l2_subdev *sd)
{
	return container_of(sd, struct gc8054, sd);
}

static int gc8054_enum_mbus_code(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state,
				 struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index > 0)
		return -EINVAL;

	code->code = GC8054_MBUS_CODE;

	return 0;
}

static int gc8054_enum_frame_size(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *state,
				  struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->code != GC8054_MBUS_CODE || fse->index > 0)
		return -EINVAL;

	fse->min_width = GC8054_NATIVE_WIDTH;
	fse->max_width = GC8054_NATIVE_WIDTH;
	fse->min_height = GC8054_NATIVE_HEIGHT;
	fse->max_height = GC8054_NATIVE_HEIGHT;

	return 0;
}

static int gc8054_set_format(struct v4l2_subdev *sd,
			     struct v4l2_subdev_state *state,
			     struct v4l2_subdev_format *fmt)
{
	struct v4l2_mbus_framefmt *mbus_fmt;

	if (fmt->pad != 0)
		return -EINVAL;

	fmt->format.width = GC8054_NATIVE_WIDTH;
	fmt->format.height = GC8054_NATIVE_HEIGHT;
	fmt->format.code = GC8054_MBUS_CODE;
	fmt->format.field = V4L2_FIELD_NONE;
	fmt->format.colorspace = V4L2_COLORSPACE_RAW;
	fmt->format.ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	fmt->format.quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->format.xfer_func = V4L2_XFER_FUNC_NONE;

	mbus_fmt = v4l2_subdev_state_get_format(state, 0);
	*mbus_fmt = fmt->format;

	return 0;
}

static int gc8054_init_state(struct v4l2_subdev *sd,
			     struct v4l2_subdev_state *state)
{
	struct v4l2_subdev_format fmt = {
		.which = V4L2_SUBDEV_FORMAT_TRY,
		.pad = 0,
		.format = {
			.code = GC8054_MBUS_CODE,
			.width = GC8054_NATIVE_WIDTH,
			.height = GC8054_NATIVE_HEIGHT,
		},
	};

	return gc8054_set_format(sd, state, &fmt);
}

static int gc8054_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct gc8054 *s = to_gc8054(sd);
	u64 id;
	int ret;

	if (!enable) {
		ret = cci_write(s->regmap, GC8054_STREAM_REG, 0, NULL);
		if (ret)
			dev_err(s->dev, "stream off failed: %d\n", ret);
		else
			dev_info(s->dev, "stream off\n");
		return ret;
	}

	ret = cci_read(s->regmap, GC8054_REG_CHIP_ID, &id, NULL);
	if (ret) {
		dev_err(s->dev, "chip id read failed: %d (sensor powered?)\n",
			ret);
		return ret;
	}

	if (id != GC8054_CHIP_ID) {
		dev_err(s->dev, "chip id mismatch: 0x%04llx != 0x%04x\n",
			id, GC8054_CHIP_ID);
		return -ENXIO;
	}

	dev_info(s->dev, "GC8054 id 0x%04llx, initialising\n", id);

	ret = cci_multi_reg_write(s->regmap, gc8054_init_regs,
				  ARRAY_SIZE(gc8054_init_regs), NULL);
	if (ret)
		goto err;

	ret = cci_write(s->regmap, GC8054_STREAM_REG, 0, NULL);
	if (ret)
		goto err;

	ret = cci_multi_reg_write(s->regmap, gc8054_mode_3264x2448,
				  ARRAY_SIZE(gc8054_mode_3264x2448), NULL);
	if (ret)
		goto err;

	ret = cci_write(s->regmap, GC8054_STREAM_REG, GC8054_STREAM_ON, NULL);
	if (ret)
		goto err;

	dev_info(s->dev, "stream on: 3264x2448 SGRBG10, 4 lanes\n");

	return 0;

err:
	dev_err(s->dev, "sensor init failed: %d\n", ret);
	return ret;
}

static const struct v4l2_subdev_video_ops gc8054_video_ops = {
	.s_stream = gc8054_s_stream,
};

static const struct v4l2_subdev_pad_ops gc8054_pad_ops = {
	.enum_mbus_code = gc8054_enum_mbus_code,
	.enum_frame_size = gc8054_enum_frame_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = gc8054_set_format,
};

static const struct v4l2_subdev_ops gc8054_subdev_ops = {
	.video = &gc8054_video_ops,
	.pad = &gc8054_pad_ops,
};

static const struct v4l2_subdev_internal_ops gc8054_internal_ops = {
	.init_state = gc8054_init_state,
};

static int gc8054_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct gc8054 *s;
	int ret;

	s = devm_kzalloc(dev, sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;

	s->dev = dev;
	mutex_init(&s->lock);

	s->regmap = devm_cci_regmap_init_i2c(client, 16);
	if (IS_ERR(s->regmap))
		return dev_err_probe(dev, PTR_ERR(s->regmap),
				     "failed to init CCI\n");

	v4l2_i2c_subdev_init(&s->sd, client, &gc8054_subdev_ops);
	s->sd.internal_ops = &gc8054_internal_ops;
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

	dev_info(dev, "GC8054 subdev registered (I2C 0x%02x)\n", client->addr);

	return 0;

err_subdev:
	v4l2_subdev_cleanup(&s->sd);
err_entity:
	media_entity_cleanup(&s->sd.entity);
	return ret;
}

static void gc8054_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
}

static const struct of_device_id gc8054_of_match[] = {
	{ .compatible = "galaxycore,gc8054" },
	{ }
};
MODULE_DEVICE_TABLE(of, gc8054_of_match);

static const struct i2c_device_id gc8054_id[] = {
	{ "gc8054" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, gc8054_id);

static struct i2c_driver gc8054_i2c_driver = {
	.driver = {
		.name = "gc8054",
		.of_match_table = gc8054_of_match,
	},
	.probe = gc8054_probe,
	.remove = gc8054_remove,
	.id_table = gc8054_id,
};
module_i2c_driver(gc8054_i2c_driver);

MODULE_DESCRIPTION("GalaxyCore GC8054 camera sensor driver");
MODULE_LICENSE("GPL");
