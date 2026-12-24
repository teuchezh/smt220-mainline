// SPDX-License-Identifier: GPL-2.0
/*
 * Minimal static V4L2/media bring-up helper for SM-T220 camera capture.
 * Discovers the sensor -> seninf -> camsv -> video pipeline from /dev/media0
 * and captures raw Bayer frames.
 *
 * Usage: gta7-cam-capture out.raw want timeout sensor [pre_delay_ms] [save_index]
 *   sensor: gc8054 (rear 3264x2448 SGRBG10) or gc02m1 (front 1600x1200 SRGGB10)
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/media.h>
#include <linux/media-bus-format.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define MAX_ENTS 32
#define MAX_LINKS 64

struct ent {
	unsigned int id;
	char name[64];
	unsigned int major, minor;
	unsigned int type;
	unsigned int num_pads, num_links;
};

static int find_devnode(const struct ent *e, char *out, size_t outlen)
{
	const char *dirs[] = { "/dev", "/dev/v4l", "/dev/v4l/by-id" };
	char path[512];
	unsigned int i;

	for (i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
		DIR *d = opendir(dirs[i]);
		struct dirent *de;

		if (!d)
			continue;
		while ((de = readdir(d)) != NULL) {
			struct stat st;

			if (de->d_name[0] == '.')
				continue;
			snprintf(path, sizeof(path), "%s/%s", dirs[i], de->d_name);
			if (stat(path, &st) || !S_ISCHR(st.st_mode))
				continue;
			if (major(st.st_rdev) == e->major &&
			    minor(st.st_rdev) == e->minor) {
				snprintf(out, outlen, "%s", path);
				closedir(d);
				return 0;
			}
		}
		closedir(d);
	}
	return -1;
}

static int enum_all_entities(int mfd, struct ent *ents, int max)
{
	struct media_entity_desc ed;
	int n = 0;
	uint32_t next = MEDIA_ENT_ID_FLAG_NEXT;

	while (n < max) {
		memset(&ed, 0, sizeof(ed));
		ed.id = next;
		if (ioctl(mfd, MEDIA_IOC_ENUM_ENTITIES, &ed) < 0)
			break;
		ents[n].id = ed.id;
		snprintf(ents[n].name, sizeof(ents[n].name), "%s", ed.name);
		ents[n].major = ed.dev.major;
		ents[n].minor = ed.dev.minor;
		ents[n].type = ed.type;
		ents[n].num_pads = ed.pads;
		ents[n].num_links = ed.links;

		{
			char dev[512] = "?";

			if (ed.dev.major &&
			    find_devnode(&ents[n], dev, sizeof(dev)))
				snprintf(dev, sizeof(dev), "?");
			printf("entity %2u: \"%s\" type=0x%x dev=%u:%u node=%s pads=%u links=%u\n",
			       ed.id, ed.name, ed.type, ed.dev.major,
			       ed.dev.minor, dev, ed.pads, ed.links);
		}
		next = ed.id | MEDIA_ENT_ID_FLAG_NEXT;
		n++;
	}
	return n;
}

static struct ent *find_ent_id(struct ent *ents, int n, unsigned int id)
{
	int i;

	for (i = 0; i < n; i++)
		if (ents[i].id == id)
			return &ents[i];
	return NULL;
}

static struct ent *find_ent_substr(struct ent *ents, int n, const char *substr)
{
	int i;

	for (i = 0; i < n; i++)
		if (strstr(ents[i].name, substr))
			return &ents[i];
	return NULL;
}

static int get_links(int mfd, const struct ent *e, struct media_link_desc *links,
		     int max, struct media_pad_desc *pads)
{
	struct media_links_enum le;

	memset(&le, 0, sizeof(le));
	memset(links, 0, sizeof(*links) * max);
	le.entity = e->id;
	le.pads = pads;
	le.links = links;
	if (ioctl(mfd, MEDIA_IOC_ENUM_LINKS, &le) < 0) {
		fprintf(stderr, "ENUM_LINKS %s: %s\n", e->name, strerror(errno));
		return -1;
	}
	return (int)e->num_links;
}

static int set_subdev_fmt(const struct ent *e, unsigned int pad,
			  uint32_t code, unsigned int w, unsigned int h,
			  int ignore_err)
{
	char dev[512];
	struct v4l2_subdev_format fmt;
	int fd, ret;

	if (find_devnode(e, dev, sizeof(dev))) {
		fprintf(stderr, "no devnode for %s\n", e->name);
		return -1;
	}
	fd = open(dev, O_RDWR);
	if (fd < 0) {
		perror(dev);
		return -1;
	}

	memset(&fmt, 0, sizeof(fmt));
	fmt.which = V4L2_SUBDEV_FORMAT_ACTIVE;
	fmt.pad = pad;
	fmt.format.code = code;
	fmt.format.width = w;
	fmt.format.height = h;
	fmt.format.field = V4L2_FIELD_NONE;

	ret = ioctl(fd, VIDIOC_SUBDEV_S_FMT, &fmt);
	printf("S_FMT %s (%s) pad %u -> %dx%d code=0x%x: rc=%d (%s)\n",
	       e->name, dev, pad, fmt.format.width, fmt.format.height,
	       fmt.format.code, ret, ret ? strerror(errno) : "ok");

	memset(&fmt, 0, sizeof(fmt));
	fmt.which = V4L2_SUBDEV_FORMAT_ACTIVE;
	fmt.pad = pad;
	if (ioctl(fd, VIDIOC_SUBDEV_G_FMT, &fmt) == 0)
		printf("G_FMT %s pad %u: %dx%d code=0x%x field=%u\n",
		       e->name, pad, fmt.format.width, fmt.format.height,
		       fmt.format.code, fmt.format.field);
	close(fd);
	return ignore_err ? 0 : ret;
}

static void hexdump(const unsigned char *p, size_t n)
{
	size_t i;

	for (i = 0; i < n && i < 64; i++) {
		printf("%02x ", p[i]);
		if ((i & 15) == 15)
			printf("\n");
	}
	if (n < 64 || (n & 15))
		printf("\n");
}

int main(int argc, char **argv)
{
	const char *outpath = argc > 1 ? argv[1] : "/tmp/frame.raw";
	int want = argc > 2 ? atoi(argv[2]) : 3;
	int timeout_ms = argc > 3 ? atoi(argv[3]) : 5000;
	const char *sensor = argc > 4 ? argv[4] : "gc8054";
	int pre_delay = argc > 5 ? atoi(argv[5]) : 0;
	int save_index = argc > 6 ? atoi(argv[6]) : 0;
	unsigned int mbus_code, fourcc, width, height;
	struct ent ents[MAX_ENTS];
	struct ent *es, *ev, *ec, *evid;
	struct media_link_desc links[MAX_LINKS];
	struct media_pad_desc pads[64];
	int mfd, vfd, n, i, ret, captured = 0;
	unsigned int sens_pad = 0, seninf_sink = 0, seninf_src = 0, camsv_pad = 0;
	int num_inputs_before = 0;
	struct v4l2_format fmt;
	enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	struct v4l2_requestbuffers req;
	struct {
		void *addr;
		size_t length;
	} bufs[4];
	FILE *f;
	char vdev[512];

	if (!strcmp(sensor, "gc02m1") || !strcmp(sensor, "front")) {
		mbus_code = MEDIA_BUS_FMT_SRGGB10_1X10;
		fourcc = v4l2_fourcc('M', 'B', 'R', 'A');
		width = 1600;
		height = 1200;
		sensor = "gc02m1";
	} else {
		mbus_code = MEDIA_BUS_FMT_SGRBG10_1X10;
		fourcc = v4l2_fourcc('M', 'B', 'g', 'A');
		width = 3264;
		height = 2448;
		sensor = "gc8054";
	}

	mfd = open("/dev/media0", O_RDWR);
	if (mfd < 0) {
		perror("/dev/media0");
		return 1;
	}
	n = enum_all_entities(mfd, ents, MAX_ENTS);
	if (!n) {
		fprintf(stderr, "no media entities\n");
		return 1;
	}

	es = find_ent_substr(ents, n, sensor);
	if (!es) {
		fprintf(stderr, "sensor entity \"%s\" not found\n", sensor);
		return 1;
	}
	ev = find_ent_substr(ents, n, "seninf");
	if (!ev) {
		fprintf(stderr, "seninf entity not found\n");
		return 1;
	}

	/* sensor pad 0 -> seninf sink pad (which DT port the sensor uses) */
	if (get_links(mfd, es, links, MAX_LINKS, pads) < 0)
		return 1;
	for (i = 0; i < (int)es->num_links; i++) {
		if (links[i].source.entity == es->id &&
		    links[i].sink.entity == ev->id) {
			sens_pad = links[i].source.index;
			seninf_sink = links[i].sink.index;
			break;
		}
	}
	printf("sensor %s pad %u -> seninf sink pad %u\n",
	       es->name, sens_pad, seninf_sink);

	/* Count connected inputs before this one: route output = 4 + n. */
	for (i = 0; i < n; i++) {
		struct ent *e = &ents[i];
		int j, cnt;

		if (e == ev || e == es)
			continue;
		if (!(e->type == MEDIA_ENT_T_V4L2_SUBDEV_SENSOR ||
		      strstr(e->name, "gc8054") || strstr(e->name, "gc02m1")))
			continue;
		cnt = get_links(mfd, e, links, MAX_LINKS, pads);
		for (j = 0; j < cnt && j < (int)e->num_links; j++) {
			if (links[j].source.entity == e->id &&
			    links[j].sink.entity == ev->id &&
			    links[j].sink.index < seninf_sink)
				num_inputs_before++;
		}
	}
	/* Source pads are 4..7. */
	seninf_src = 4 + num_inputs_before;
	printf("route: seninf sink %u -> source %u\n", seninf_sink, seninf_src);

	/* Find the camsv entity linked from that seninf source pad. */
	if (get_links(mfd, ev, links, MAX_LINKS, pads) < 0)
		return 1;
	ec = NULL;
	for (i = 0; i < (int)ev->num_links; i++) {
		if (links[i].source.entity == ev->id &&
		    links[i].source.index == seninf_src) {
			ec = find_ent_id(ents, n, links[i].sink.entity);
			camsv_pad = links[i].sink.index;
			break;
		}
	}
	if (!ec) {
		fprintf(stderr, "no camsv linked from seninf pad %u\n", seninf_src);
		return 1;
	}
	printf("camsv entity: %s pad %u\n", ec->name, camsv_pad);

	/* Video node is "<camsv name> video stream". */
	evid = NULL;
	for (i = 0; i < n; i++) {
		if (strstr(ents[i].name, ec->name) &&
		    strstr(ents[i].name, "video")) {
			evid = &ents[i];
			break;
		}
	}
	if (!evid) {
		fprintf(stderr, "no video entity for %s\n", ec->name);
		return 1;
	}
	if (find_devnode(evid, vdev, sizeof(vdev))) {
		fprintf(stderr, "no devnode for %s\n", evid->name);
		return 1;
	}
	printf("video: %s (%s)\n", evid->name, vdev);

	set_subdev_fmt(es, sens_pad, mbus_code, width, height, 0);
	set_subdev_fmt(ev, seninf_sink, mbus_code, width, height, 1);
	set_subdev_fmt(ev, seninf_src, mbus_code, width, height, 1);
	set_subdev_fmt(ec, camsv_pad, mbus_code, width, height, 0);
	close(mfd);

	vfd = open(vdev, O_RDWR);
	if (vfd < 0) {
		perror(vdev);
		return 1;
	}

	memset(&fmt, 0, sizeof(fmt));
	fmt.type = type;
	fmt.fmt.pix_mp.width = width;
	fmt.fmt.pix_mp.height = height;
	fmt.fmt.pix_mp.pixelformat = fourcc;
	fmt.fmt.pix_mp.field = V4L2_FIELD_NONE;
	fmt.fmt.pix_mp.num_planes = 1;
	ret = ioctl(vfd, VIDIOC_S_FMT, &fmt);
	if (ret < 0) {
		perror("VIDIOC_S_FMT");
		return 1;
	}
	printf("VIDIOC_S_FMT: %ux%u fourcc=0x%08x bpl=%u sizeimage=%u planes=%u\n",
	       fmt.fmt.pix_mp.width, fmt.fmt.pix_mp.height,
	       fmt.fmt.pix_mp.pixelformat, fmt.fmt.pix_mp.plane_fmt[0].bytesperline,
	       fmt.fmt.pix_mp.plane_fmt[0].sizeimage, fmt.fmt.pix_mp.num_planes);

	memset(&req, 0, sizeof(req));
	req.count = 4;
	req.type = type;
	req.memory = V4L2_MEMORY_MMAP;
	ret = ioctl(vfd, VIDIOC_REQBUFS, &req);
	if (ret < 0) {
		perror("VIDIOC_REQBUFS");
		return 1;
	}
	printf("REQBUFS count=%u\n", req.count);

	for (i = 0; i < (int)req.count; i++) {
		struct v4l2_buffer b;
		struct v4l2_plane planes[1];

		memset(&b, 0, sizeof(b));
		memset(planes, 0, sizeof(planes));
		b.type = type;
		b.memory = V4L2_MEMORY_MMAP;
		b.index = i;
		b.length = 1;
		b.m.planes = planes;
		if (ioctl(vfd, VIDIOC_QUERYBUF, &b) < 0) {
			perror("VIDIOC_QUERYBUF");
			return 1;
		}
		bufs[i].length = planes[0].length;
		bufs[i].addr = mmap(NULL, bufs[i].length, PROT_READ | PROT_WRITE,
				    MAP_SHARED, vfd, planes[0].m.mem_offset);
		if (bufs[i].addr == MAP_FAILED) {
			perror("mmap");
			return 1;
		}
	}

	if (ioctl(vfd, VIDIOC_STREAMON, &type) < 0) {
		perror("VIDIOC_STREAMON");
		return 1;
	}
	printf("STREAMON ok\n");
	fflush(stdout);
	if (pre_delay > 0) {
		printf("sleeping %d ms before queueing/polling\n", pre_delay);
		fflush(stdout);
		usleep(pre_delay * 1000);
	}
	for (i = 0; i < (int)req.count; i++) {
		struct v4l2_buffer b;
		struct v4l2_plane planes[1];

		memset(&b, 0, sizeof(b));
		memset(planes, 0, sizeof(planes));
		b.type = type;
		b.memory = V4L2_MEMORY_MMAP;
		b.index = i;
		b.length = 1;
		b.m.planes = planes;
		if (ioctl(vfd, VIDIOC_QBUF, &b) < 0) {
			perror("VIDIOC_QBUF");
			return 1;
		}
	}

	while (captured < want) {
		struct v4l2_buffer b;
		struct v4l2_plane planes[1];
		struct pollfd pfd = { .fd = vfd, .events = POLLIN };
		unsigned char *data;
		size_t len, k, nonzero = 0;
		unsigned int minb = 255, maxb = 0;
		struct timespec ts;

		ret = poll(&pfd, 1, timeout_ms);
		if (ret <= 0) {
			printf("poll timeout/fail ret=%d errno=%d\n", ret, errno);
			break;
		}
		memset(&b, 0, sizeof(b));
		memset(planes, 0, sizeof(planes));
		b.type = type;
		b.memory = V4L2_MEMORY_MMAP;
		b.length = 1;
		b.m.planes = planes;
		if (ioctl(vfd, VIDIOC_DQBUF, &b) < 0) {
			printf("VIDIOC_DQBUF failed: %s\n", strerror(errno));
			break;
		}
		data = bufs[b.index].addr;
		len = planes[0].bytesused;
		if (!len)
			len = planes[0].length;
		for (k = 0; k < len; k++) {
			unsigned int v = data[k];

			if (v)
				nonzero++;
			if (v < minb)
				minb = v;
			if (v > maxb)
				maxb = v;
		}
		clock_gettime(CLOCK_MONOTONIC, &ts);
		printf("DQBUF idx=%u seq=%u bytesused=%u len=%u min=%u max=%u nonzero=%zu/%zu t=%ld.%09ld\n",
		       b.index, b.sequence, planes[0].bytesused,
		       planes[0].length, minb, maxb, nonzero, len,
		       (long)ts.tv_sec, ts.tv_nsec);
		printf("first 64 bytes:\n");
		hexdump(data, len);

		if (captured == save_index) {
			f = fopen(outpath, "wb");
			if (!f) {
				perror(outpath);
			} else {
				fwrite(data, 1, len, f);
				fclose(f);
				printf("saved %zu bytes to %s\n", len, outpath);
			}
		}
		if (minb == maxb) {
			printf("WARNING: frame is constant (0x%02x)\n", minb);
		}
		captured++;
		if (ioctl(vfd, VIDIOC_QBUF, &b) < 0) {
			perror("requeue QBUF");
			break;
		}
	}

	ioctl(vfd, VIDIOC_STREAMOFF, &type);
	for (i = 0; i < (int)req.count; i++)
		munmap(bufs[i].addr, bufs[i].length);
	close(vfd);
	printf("done: captured=%d\n", captured);
	return captured ? 0 : 2;
}
