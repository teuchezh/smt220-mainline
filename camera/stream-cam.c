// SPDX-License-Identifier: GPL-2.0
/*
 * Continuous V4L2 streaming + on-the-fly AE for SM-T220 (GC8054 rear / GC02M1 front).
 * Discovers sensor -> seninf -> camsv -> video from /dev/media0 (like gta7-cam-capture),
 * mmaps several buffers, measures frame timing/fps, computes RAW stats periodically and
 * updates sensor exposure/gain registers over i2c while streaming.
 *
 * Build: aarch64-linux-gnu-gcc -static -O2 -o stream-cam stream-cam.c
 * Usage: stream-cam [options] gc8054|gc02m1
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/media.h>
#include <linux/media-bus-format.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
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
		if (!d) continue;
		while ((de = readdir(d)) != NULL) {
			struct stat st;
			if (de->d_name[0] == '.') continue;
			snprintf(path, sizeof(path), "%s/%s", dirs[i], de->d_name);
			if (stat(path, &st) || !S_ISCHR(st.st_mode)) continue;
			if (major(st.st_rdev) == e->major && minor(st.st_rdev) == e->minor) {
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
		if (ioctl(mfd, MEDIA_IOC_ENUM_ENTITIES, &ed) < 0) break;
		ents[n].id = ed.id;
		snprintf(ents[n].name, sizeof(ents[n].name), "%s", ed.name);
		ents[n].major = ed.dev.major;
		ents[n].minor = ed.dev.minor;
		ents[n].type = ed.type;
		ents[n].num_pads = ed.pads;
		ents[n].num_links = ed.links;
		next = ed.id | MEDIA_ENT_ID_FLAG_NEXT;
		n++;
	}
	return n;
}

static struct ent *find_ent_id(struct ent *ents, int n, unsigned int id)
{
	for (int i = 0; i < n; i++)
		if (ents[i].id == id) return &ents[i];
	return NULL;
}

static struct ent *find_ent_substr(struct ent *ents, int n, const char *substr)
{
	for (int i = 0; i < n; i++)
		if (strstr(ents[i].name, substr)) return &ents[i];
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

static int set_subdev_fmt(const struct ent *e, unsigned int pad, uint32_t code,
			  unsigned int w, unsigned int h, int ignore_err)
{
	char dev[512];
	struct v4l2_subdev_format fmt;
	int fd, ret;

	if (find_devnode(e, dev, sizeof(dev))) {
		fprintf(stderr, "no devnode for %s\n", e->name);
		return -1;
	}
	fd = open(dev, O_RDWR);
	if (fd < 0) { perror(dev); return -1; }
	memset(&fmt, 0, sizeof(fmt));
	fmt.which = V4L2_SUBDEV_FORMAT_ACTIVE;
	fmt.pad = pad;
	fmt.format.code = code;
	fmt.format.width = w;
	fmt.format.height = h;
	fmt.format.field = V4L2_FIELD_NONE;
	ret = ioctl(fd, VIDIOC_SUBDEV_S_FMT, &fmt);
	close(fd);
	if (ret < 0 && !ignore_err) {
		fprintf(stderr, "S_FMT %s pad %u: %s\n", e->name, pad, strerror(errno));
		return ret;
	}
	return ignore_err ? 0 : ret;
}

static double now_s(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* ---- I2C sensor control ---- */
struct sensor {
	const char *name;
	int fd;
	uint16_t addr;
	int is_rear;
	/* exposure state */
	int shutter;
	int gain_reg;      /* rear: 1024 = 1x; front: gain index 0..15 */
	int framelen;
	int max_shutter;
	int pref_shutter;
	int max_gain;      /* rear: reg max; front: max index */
};

static const double front_again[16] = {
	1.0, 1.5, 1.987, 2.46, 3.09, 3.54, 4.05, 4.485,
	4.975, 5.564, 6.123, 6.557, 7.041, 7.506, 8.021, 10.095
};

static int i2c_msg(int fd, uint16_t addr, uint8_t *buf, int len)
{
	struct i2c_msg m = { .addr = addr, .flags = 0, .len = (uint16_t)len, .buf = buf };
	struct i2c_rdwr_ioctl_data d = { .msgs = &m, .nmsgs = 1 };
	return ioctl(fd, I2C_RDWR, &d);
}

static int wr16(struct sensor *s, uint16_t reg, uint8_t val)
{
	uint8_t b[3] = { (uint8_t)(reg >> 8), (uint8_t)reg, val };
	return i2c_msg(s->fd, s->addr, b, 3) < 0 ? -1 : 0;
}

static int wr8(struct sensor *s, uint8_t reg, uint8_t val)
{
	uint8_t b[2] = { reg, val };
	return i2c_msg(s->fd, s->addr, b, 2) < 0 ? -1 : 0;
}

static double rear_gain(const struct sensor *s) { return s->gain_reg / 1024.0; }
static double front_gain(const struct sensor *s) { return front_again[s->gain_reg & 15]; }
static double sensor_gain(const struct sensor *s)
{
	return s->is_rear ? rear_gain(s) : front_gain(s);
}

static int sensor_apply(struct sensor *s, int new_shutter, int new_gain_reg)
{
	int errs = 0;

	if (new_shutter < 4) new_shutter = 4;
	if (new_shutter > s->max_shutter) new_shutter = s->max_shutter;
	if (s->is_rear) {
		if (new_gain_reg < 1024) new_gain_reg = 1024;
		if (new_gain_reg > s->max_gain) new_gain_reg = s->max_gain;
	} else {
		if (new_gain_reg < 0) new_gain_reg = 0;
		if (new_gain_reg > s->max_gain) new_gain_reg = s->max_gain;
	}
	int fl = new_shutter + 16;
	int maxfl = s->is_rear ? 65534 : 16383;
	if (fl > maxfl) fl = maxfl;

	if (s->is_rear) {
		errs += wr16(s, 0x008c, 0x00);
		if (fl >= s->framelen) {
			errs += wr16(s, 0x0340, fl >> 8); errs += wr16(s, 0x0341, fl & 0xff);
			errs += wr16(s, 0x0202, new_shutter >> 8); errs += wr16(s, 0x0203, new_shutter & 0xff);
		} else {
			errs += wr16(s, 0x0202, new_shutter >> 8); errs += wr16(s, 0x0203, new_shutter & 0xff);
			errs += wr16(s, 0x0340, fl >> 8); errs += wr16(s, 0x0341, fl & 0xff);
		}
		errs += wr16(s, 0x0204, new_gain_reg >> 8); errs += wr16(s, 0x0205, new_gain_reg & 0xff);
	} else {
		errs += wr8(s, 0xfe, 0x00);
		if (fl >= s->framelen) {
			errs += wr8(s, 0x41, (fl >> 8) & 0x3f); errs += wr8(s, 0x42, fl & 0xff);
			errs += wr8(s, 0x03, (new_shutter >> 8) & 0x3f); errs += wr8(s, 0x04, new_shutter & 0xff);
		} else {
			errs += wr8(s, 0x03, (new_shutter >> 8) & 0x3f); errs += wr8(s, 0x04, new_shutter & 0xff);
			errs += wr8(s, 0x41, (fl >> 8) & 0x3f); errs += wr8(s, 0x42, fl & 0xff);
		}
		errs += wr8(s, 0xb6, new_gain_reg & 0x0f);
	}
	if (errs) return -1;
	s->shutter = new_shutter;
	s->gain_reg = new_gain_reg;
	s->framelen = fl;
	return 0;
}

static int sensor_init(struct sensor *s)
{
	if (s->is_rear) {
		s->fd = open("/dev/i2c-2", O_RDWR);
		if (s->fd < 0) { perror("/dev/i2c-2"); return -1; }
		s->addr = 0x31;
		/* AF actuator GT9772/GT9769 at 0x0c: advance mode + best focus pos 0 */
		i2c_msg(s->fd, 0x0c, (uint8_t[]){0xed, 0xab}, 2);
		i2c_msg(s->fd, 0x0c, (uint8_t[]){0x03, 0x00}, 2);
		i2c_msg(s->fd, 0x0c, (uint8_t[]){0x04, 0x00}, 2);
	} else {
		s->fd = open("/dev/i2c-4", O_RDWR);
		if (s->fd < 0) { perror("/dev/i2c-4"); return -1; }
		s->addr = 0x37;
		if (wr8(s, 0xfe, 0x00) || wr8(s, 0xb1, 0x04) || wr8(s, 0xb2, 0x00)) {
			fprintf(stderr, "front i2c init failed\n");
			return -1;
		}
	}
	return sensor_apply(s, s->shutter, s->gain_reg);
}

/* Solve exposure: prefer shutter up to pref_shutter, then gain, then extra shutter. */
static void solve_exposure(const struct sensor *s, double desired_total,
			   int *out_shutter, int *out_gain_reg)
{
	int sh = s->max_shutter, gr = s->gain_reg;
	if (desired_total < 4.0) desired_total = 4.0;

	if (s->is_rear) {
		double max_gain = s->max_gain / 1024.0;
		if (desired_total <= s->pref_shutter) {
			gr = 1024;
			sh = (int)(desired_total + 0.5);
		} else {
			double g = desired_total / s->pref_shutter;
			if (g <= max_gain) {
				gr = (int)(g * 1024.0 + 0.5);
				if (gr < 1024) gr = 1024;
				sh = (int)(desired_total / (gr / 1024.0) + 0.5);
			} else {
				gr = s->max_gain;
				sh = (int)(desired_total / max_gain + 0.5);
			}
		}
	} else {
		double max_gain = front_again[s->max_gain & 15];
		if (desired_total <= s->pref_shutter) {
			gr = 0;
			sh = (int)(desired_total + 0.5);
		} else {
			double need = desired_total / s->pref_shutter;
			int found = -1;
			for (int i = 1; i <= s->max_gain; i++) {
				if (front_again[i] >= need) { found = i; break; }
			}
			if (found >= 0) {
				gr = found;
				sh = (int)(desired_total / front_again[gr] + 0.5);
			} else {
				gr = s->max_gain;
				sh = (int)(desired_total / max_gain + 0.5);
			}
		}
	}
	if (sh < 4) sh = 4;
	if (sh > s->max_shutter) sh = s->max_shutter;
	*out_shutter = sh;
	*out_gain_reg = gr;
}

/* Decode one MTISP packed 10-bit pixel at bit offset idx*10 (3-byte read). */
struct stats {
	double mean, p50, p99, p999, clip, sigma;
};

static inline int get_pix(const uint8_t *d, size_t nbytes, size_t idx)
{
	size_t bit = idx * 10;
	size_t byte = bit >> 3;
	int sh = bit & 7;
	if (byte + 2 >= nbytes) return 0;
	uint32_t v = d[byte] | ((uint32_t)d[byte + 1] << 8) | ((uint32_t)d[byte + 2] << 16);
	return (v >> sh) & 1023;
}

/* Sampled stats: every 4th pixel for histogram, sparse same-color grid for noise. */
static void compute_stats(const uint8_t *data, size_t nbytes, int W, int H, struct stats *st)
{
	size_t npix = (size_t)W * H;
	long hist[1024] = { 0 };
	double sum = 0; long clip = 0;
	double nsum = 0; size_t ncnt = 0;
	size_t step = 4, nvals = 0;

	for (size_t idx = 0; idx + 8 < npix; idx += step) {
		int v = get_pix(data, nbytes, idx);
		hist[v]++; sum += v;
		if (v >= 1000) clip++;
		nvals++;
	}
	for (int y = 2; y < H - 2; y += 2) {
		size_t row = (size_t)y * W;
		for (int x = 16; x < W - 16; x += 8) {
			double c = get_pix(data, nbytes, row + x);
			double l = get_pix(data, nbytes, row + x - 2);
			double r = get_pix(data, nbytes, row + x + 2);
			double d = c - 0.5 * (l + r);
			nsum += d < 0 ? -d : d;
			ncnt++;
		}
	}
	size_t target50 = nvals / 2, target99 = (size_t)(nvals * 0.99);
	size_t target999 = (size_t)(nvals * 0.999);
	long cum = 0; int p50 = 0, p99 = 0, p999 = 0;
	int got50 = 0, got99 = 0, got999 = 0;
	for (int v = 0; v < 1024; v++) {
		cum += hist[v];
		if (!got50 && cum >= (long)target50) { p50 = v; got50 = 1; }
		if (!got99 && cum >= (long)target99) { p99 = v; got99 = 1; }
		if (!got999 && cum >= (long)target999) { p999 = v; got999 = 1; }
	}
	st->mean = nvals ? sum / nvals : 0;
	st->p50 = p50; st->p99 = p99; st->p999 = p999;
	st->clip = nvals ? (double)clip / nvals : 0;
	st->sigma = ncnt ? nsum / ncnt / 0.6745 / 0.7071 : 0;
}

struct worker {
	pthread_mutex_t mu;
	pthread_cond_t cv;
	int busy, pending, stop, ae;
	uint8_t *buf;
	size_t len;
	int W, H;
	struct sensor *s;
	int target;
	double target_sig;
	int job_frame;
	uint32_t job_seq;
	int stats_count, ae_updates;
};

static void *worker_fn(void *arg)
{
	struct worker *w = arg;

	for (;;) {
		pthread_mutex_lock(&w->mu);
		while (!w->pending && !w->stop)
			pthread_cond_wait(&w->cv, &w->mu);
		if (w->stop && !w->pending) {
			pthread_mutex_unlock(&w->mu);
			break;
		}
		w->pending = 0;
		size_t len = w->len;
		int W = w->W, H = w->H;
		int frames = w->job_frame;
		uint32_t seq = w->job_seq;
		pthread_mutex_unlock(&w->mu);

		struct stats st;
		compute_stats(w->buf, len, W, H, &st);
		w->stats_count++;
		printf("STATS n=%d seq=%u mean=%.2f p50=%.0f p99=%.0f p999=%.0f clip=%.4f sigma=%.2f\n",
		       frames, seq, st.mean, st.p50, st.p99, st.p999, st.clip, st.sigma);
		if (w->ae) {
			struct sensor *s = w->s;
			double sig = st.p99 - 64.0;
			double cur_gain = sensor_gain(s);
			double cur_total = s->shutter * cur_gain;
			double eff_target = w->target_sig;
			int need_update = 0;
			if (st.clip > 0.005) { eff_target = w->target_sig * 0.80; need_update = 1; }
			else if (sig < w->target_sig * 0.90 || sig > w->target_sig * 1.10) need_update = 1;
			if (sig < 1.0) sig = 1.0;
			if (need_update) {
				double factor = eff_target / sig;
				if (factor > 4.0) factor = 4.0;
				if (factor < 0.25) factor = 0.25;
				double desired = cur_total * factor;
				int ns, ng;
				solve_exposure(s, desired, &ns, &ng);
				if (ns != s->shutter || ng != s->gain_reg) {
					int osh = s->shutter, ogr = s->gain_reg;
					int r = sensor_apply(s, ns, ng);
					w->ae_updates++;
					printf("AE n=%d p99=%.0f clip=%.4f %s shutter=%d->%d gain_%s=%d->%d framelen=%d rc=%d\n",
					       frames, st.p99, st.clip,
					       s->is_rear ? "rear" : "front",
					       osh, s->shutter, s->is_rear ? "reg" : "idx",
					       ogr, s->gain_reg, s->shutter + 16, r);
				} else {
					printf("AE n=%d p99=%.0f clip=%.4f no-op (at limits)\n",
					       frames, st.p99, st.clip);
				}
			} else {
				printf("AE n=%d p99=%.0f in-band (target=%d) hold shutter=%d gain=%.3fx\n",
				       frames, st.p99, w->target, s->shutter, cur_gain);
			}
		}
		fflush(stdout);

		pthread_mutex_lock(&w->mu);
		w->busy = 0;
		pthread_mutex_unlock(&w->mu);
	}
	return NULL;
}

int main(int argc, char **argv)
{
	int duration = 10, max_frames = 0, save_frame = -1;
	int stats_every = 5, pre_delay = 1200, nbuf = 6;
	int ae = 0, target = 600;
	const char *outpath = NULL;
	struct sensor s;
	memset(&s, 0, sizeof(s));
	const char *sensor_arg = NULL;

	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--duration") && i + 1 < argc) duration = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--frames") && i + 1 < argc) max_frames = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--out") && i + 1 < argc) outpath = argv[++i];
		else if (!strcmp(argv[i], "--save-frame") && i + 1 < argc) save_frame = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--stats-every") && i + 1 < argc) stats_every = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--ae")) ae = 1;
		else if (!strcmp(argv[i], "--target") && i + 1 < argc) target = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--pre-delay") && i + 1 < argc) pre_delay = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--buffers") && i + 1 < argc) nbuf = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--shutter") && i + 1 < argc) s.shutter = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--gain") && i + 1 < argc) s.gain_reg = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--max-shutter") && i + 1 < argc) s.max_shutter = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--pref-shutter") && i + 1 < argc) s.pref_shutter = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--max-gain") && i + 1 < argc) s.max_gain = atoi(argv[++i]);
		else if (argv[i][0] != '-') sensor_arg = argv[i];
		else { fprintf(stderr, "unknown option %s\n", argv[i]); return 1; }
	}
	if (!sensor_arg) {
		fprintf(stderr, "usage: %s [--ae --target N --duration S --frames N --out F --save-frame N --stats-every N --shutter N --gain N --pref-shutter N --max-shutter N --max-gain N] gc8054|gc02m1\n", argv[0]);
		return 1;
	}
	if (!strcmp(sensor_arg, "gc02m1") || !strcmp(sensor_arg, "front")) {
		s.name = "gc02m1"; s.is_rear = 0;
		if (!s.shutter) s.shutter = 4000;
		if (!s.max_shutter) s.max_shutter = 16367;
		if (!s.pref_shutter) s.pref_shutter = 12000;
		if (!s.max_gain) s.max_gain = 15;
		s.framelen = 1306; /* driver init default 0x051a */
	} else if (!strcmp(sensor_arg, "gc8054") || !strcmp(sensor_arg, "rear")) {
		s.name = "gc8054"; s.is_rear = 1;
		if (!s.shutter) s.shutter = 2304;
		if (!s.gain_reg) s.gain_reg = 1024;
		if (!s.max_shutter) s.max_shutter = 65000;
		if (!s.pref_shutter) s.pref_shutter = 16000;
		if (!s.max_gain) s.max_gain = 16384;
		s.framelen = 2532; /* driver init default 0x09e4 */
	} else {
		fprintf(stderr, "unknown sensor %s\n", sensor_arg);
		return 1;
	}

	unsigned int mbus_code, fourcc, width, height;
	if (!s.is_rear) {
		mbus_code = MEDIA_BUS_FMT_SRGGB10_1X10;
		fourcc = v4l2_fourcc('M', 'B', 'R', 'A');
		width = 1600; height = 1200;
	} else {
		mbus_code = MEDIA_BUS_FMT_SGRBG10_1X10;
		fourcc = v4l2_fourcc('M', 'B', 'g', 'A');
		width = 3264; height = 2448;
	}

	struct ent ents[MAX_ENTS];
	struct ent *es, *ev, *ec, *evid;
	struct media_link_desc links[MAX_LINKS];
	struct media_pad_desc pads[64];
	int mfd = open("/dev/media0", O_RDWR);
	if (mfd < 0) { perror("/dev/media0"); return 1; }
	int n = enum_all_entities(mfd, ents, MAX_ENTS);
	es = find_ent_substr(ents, n, s.name);
	ev = find_ent_substr(ents, n, "seninf");
	if (!n || !es || !ev) { fprintf(stderr, "media entities missing\n"); return 1; }
	unsigned int sens_pad = 0, seninf_sink = 0, seninf_src = 0, camsv_pad = 0;
	get_links(mfd, es, links, MAX_LINKS, pads);
	for (int i = 0; i < (int)es->num_links; i++) {
		if (links[i].source.entity == es->id && links[i].sink.entity == ev->id) {
			sens_pad = links[i].source.index;
			seninf_sink = links[i].sink.index;
			break;
		}
	}
	int num_inputs_before = 0;
	for (int i = 0; i < n; i++) {
		struct ent *e = &ents[i];
		if (e == ev || e == es) continue;
		if (!(e->type == MEDIA_ENT_T_V4L2_SUBDEV_SENSOR ||
		      strstr(e->name, "gc8054") || strstr(e->name, "gc02m1"))) continue;
		int cnt = get_links(mfd, e, links, MAX_LINKS, pads);
		for (int j = 0; j < cnt && j < (int)e->num_links; j++)
			if (links[j].source.entity == e->id && links[j].sink.entity == ev->id &&
			    links[j].sink.index < seninf_sink) num_inputs_before++;
	}
	seninf_src = 4 + num_inputs_before;
	get_links(mfd, ev, links, MAX_LINKS, pads);
	ec = NULL;
	for (int i = 0; i < (int)ev->num_links; i++) {
		if (links[i].source.entity == ev->id && links[i].source.index == seninf_src) {
			ec = find_ent_id(ents, n, links[i].sink.entity);
			camsv_pad = links[i].sink.index;
			break;
		}
	}
	if (!ec) { fprintf(stderr, "no camsv for seninf src %u\n", seninf_src); return 1; }
	evid = NULL;
	for (int i = 0; i < n; i++)
		if (strstr(ents[i].name, ec->name) && strstr(ents[i].name, "video")) { evid = &ents[i]; break; }
	if (!evid) { fprintf(stderr, "no video entity\n"); return 1; }
	char vdev[512];
	if (find_devnode(evid, vdev, sizeof(vdev))) { fprintf(stderr, "no devnode\n"); return 1; }
	set_subdev_fmt(es, sens_pad, mbus_code, width, height, 0);
	set_subdev_fmt(ev, seninf_sink, mbus_code, width, height, 1);
	set_subdev_fmt(ev, seninf_src, mbus_code, width, height, 1);
	set_subdev_fmt(ec, camsv_pad, mbus_code, width, height, 0);
	close(mfd);

	int vfd = open(vdev, O_RDWR);
	if (vfd < 0) { perror(vdev); return 1; }
	struct v4l2_format fmt;
	memset(&fmt, 0, sizeof(fmt));
	enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	fmt.type = type;
	fmt.fmt.pix_mp.width = width;
	fmt.fmt.pix_mp.height = height;
	fmt.fmt.pix_mp.pixelformat = fourcc;
	fmt.fmt.pix_mp.field = V4L2_FIELD_NONE;
	fmt.fmt.pix_mp.num_planes = 1;
	if (ioctl(vfd, VIDIOC_S_FMT, &fmt) < 0) { perror("S_FMT"); return 1; }
	size_t frame_size = fmt.fmt.pix_mp.plane_fmt[0].sizeimage;

	struct v4l2_requestbuffers req;
	memset(&req, 0, sizeof(req));
	req.count = nbuf;
	req.type = type;
	req.memory = V4L2_MEMORY_MMAP;
	if (ioctl(vfd, VIDIOC_REQBUFS, &req) < 0) { perror("REQBUFS"); return 1; }
	struct { void *addr; size_t length; } bufs[16];
	if (req.count > 16) req.count = 16;
	for (int i = 0; i < (int)req.count; i++) {
		struct v4l2_buffer b;
		struct v4l2_plane planes[1];
		memset(&b, 0, sizeof(b)); memset(planes, 0, sizeof(planes));
		b.type = type; b.memory = V4L2_MEMORY_MMAP; b.index = i; b.length = 1; b.m.planes = planes;
		if (ioctl(vfd, VIDIOC_QUERYBUF, &b) < 0) { perror("QUERYBUF"); return 1; }
		bufs[i].length = planes[0].length;
		bufs[i].addr = mmap(NULL, bufs[i].length, PROT_READ | PROT_WRITE, MAP_SHARED, vfd, planes[0].m.mem_offset);
		if (bufs[i].addr == MAP_FAILED) { perror("mmap"); return 1; }
	}
	if (ioctl(vfd, VIDIOC_STREAMON, &type) < 0) { perror("STREAMON"); return 1; }
	setvbuf(stdout, NULL, _IOLBF, 0);
	printf("STREAM sensor=%s video=%s %ux%u size=%zu bufs=%u power_delay=%dms\n",
	       s.name, vdev, width, height, frame_size, req.count, pre_delay);
	if (pre_delay > 0) usleep(pre_delay * 1000);
	if (sensor_init(&s) < 0) { fprintf(stderr, "sensor init failed\n"); return 1; }
	printf("INIT shutter=%d gain=%s framelen=%d\n", s.shutter,
	       s.is_rear ? "" : "", s.shutter + 16);
	if (s.is_rear) printf("INIT rear gain_reg=0x%04x (%.3fx)\n", s.gain_reg, sensor_gain(&s));
	else printf("INIT front gain_idx=%d (%.3fx)\n", s.gain_reg, sensor_gain(&s));

	for (int i = 0; i < (int)req.count; i++) {
		struct v4l2_buffer b; struct v4l2_plane planes[1];
		memset(&b, 0, sizeof(b)); memset(planes, 0, sizeof(planes));
		b.type = type; b.memory = V4L2_MEMORY_MMAP; b.index = i; b.length = 1; b.m.planes = planes;
		if (ioctl(vfd, VIDIOC_QBUF, &b) < 0) { perror("QBUF"); return 1; }
	}

	double t_start = now_s();
	double deadline = t_start + duration;
	double t_first = 0, t_prev = 0;
	double dt_min = 1e9, dt_max = 0, dt_sum = 0;
	int dt_count = 0;
	int frames = 0, gaps = 0, timeouts = 0, consecutive_timeouts = 0;
	uint32_t first_seq = 0, last_seq = 0, prev_seq = 0;
	int stats_count = 0, ae_updates = 0, stats_skipped = 0;
	double last_stats_t = 0;

	struct worker w;
	memset(&w, 0, sizeof(w));
	pthread_mutex_init(&w.mu, NULL);
	pthread_cond_init(&w.cv, NULL);
	w.buf = malloc(frame_size);
	w.W = width; w.H = height;
	w.s = &s;
	w.ae = ae;
	w.target = target;
	w.target_sig = target - 64.0;
	pthread_t wtid;
	if (pthread_create(&wtid, NULL, worker_fn, &w) != 0) {
		fprintf(stderr, "pthread_create failed\n");
		return 1;
	}

	while (1) {
		if (max_frames > 0 && frames >= max_frames) break;
		if (duration > 0 && now_s() >= deadline) break;
		struct pollfd pfd = { .fd = vfd, .events = POLLIN };
		int timeout_ms = 2000;
		if (duration > 0) {
			double rem = (deadline - now_s()) * 1000.0;
			if (rem < 1) break;
			if (rem < timeout_ms) timeout_ms = (int)rem;
		}
		int pr = poll(&pfd, 1, timeout_ms);
		if (pr <= 0) {
			if (duration > 0 && now_s() >= deadline) break;
			timeouts++;
			printf("POLL_TIMEOUT pr=%d errno=%d frames=%d\n", pr, errno, frames);
			if (++consecutive_timeouts >= 3) break;
			continue;
		}
		consecutive_timeouts = 0;
		struct v4l2_buffer b; struct v4l2_plane planes[1];
		memset(&b, 0, sizeof(b)); memset(planes, 0, sizeof(planes));
		b.type = type; b.memory = V4L2_MEMORY_MMAP; b.length = 1; b.m.planes = planes;
		if (ioctl(vfd, VIDIOC_DQBUF, &b) < 0) {
			if (errno == EAGAIN) continue;
			printf("DQBUF_FAIL errno=%d (%s)\n", errno, strerror(errno));
			break;
		}
		double t = now_s();
		size_t len = planes[0].bytesused ? planes[0].bytesused : planes[0].length;
		const uint8_t *data = bufs[b.index].addr;
		if (frames == 0) { first_seq = b.sequence; t_first = t; }
		else {
			double dt = t - t_prev;
			if (dt < dt_min) dt_min = dt;
			if (dt > dt_max) dt_max = dt;
			dt_sum += dt; dt_count++;
		}
		if (frames > 0 && b.sequence != prev_seq + 1)
			gaps += (int32_t)(b.sequence - prev_seq - 1);
		prev_seq = last_seq = b.sequence;
		double win = dt_count > 0 ? (t - t_first) / dt_count : 0;
		printf("FRAME n=%d seq=%u idx=%u len=%zu dt_ms=%.2f inst_fps=%.2f avg_fps=%.2f\n",
		       frames, b.sequence, b.index, len,
		       frames ? (t - t_prev) * 1000.0 : 0.0,
		       frames ? 1.0 / (t - t_prev) : 0.0,
		       win > 0 ? 1.0 / win : 0.0);

		if (outpath && frames == save_frame) {
			FILE *f = fopen(outpath, "wb");
			if (!f) perror(outpath);
			else {
				size_t wr = fwrite(data, 1, len, f);
				fclose(f);
				printf("SAVED frame=%d seq=%u bytes=%zu file=%s\n", frames, b.sequence, wr, outpath);
			}
		}

		int do_stats = (stats_every > 0 && (frames % stats_every) == 0) ||
			       (ae && (t - last_stats_t) >= 0.5);
		if (do_stats) {
			last_stats_t = t;
			pthread_mutex_lock(&w.mu);
			if (!w.busy) {
				size_t clen = len < frame_size ? len : frame_size;
				memcpy(w.buf, data, clen);
				w.len = clen;
				w.job_frame = frames;
				w.job_seq = b.sequence;
				w.pending = 1;
				w.busy = 1;
				pthread_cond_signal(&w.cv);
			} else {
				stats_skipped++;
			}
			pthread_mutex_unlock(&w.mu);
		}
		if (ioctl(vfd, VIDIOC_QBUF, &b) < 0) {
			printf("QBUF_FAIL errno=%d (%s)\n", errno, strerror(errno));
			break;
		}
		t_prev = t;
		frames++;
	}
	double t_capture_end = now_s();
	pthread_mutex_lock(&w.mu);
	w.stop = 1;
	pthread_cond_signal(&w.cv);
	pthread_mutex_unlock(&w.mu);
	pthread_join(wtid, NULL);
	stats_count = w.stats_count;
	ae_updates = w.ae_updates;
	free(w.buf);
	if (ioctl(vfd, VIDIOC_STREAMOFF, &type) < 0) perror("STREAMOFF");
	for (int i = 0; i < (int)req.count; i++) munmap(bufs[i].addr, bufs[i].length);
	close(vfd);
	if (s.fd >= 0) close(s.fd);
	double elapsed = t_capture_end - t_start;
	double span = (frames > 1) ? (t_prev - t_first) : 0;
	struct rusage ru;
	getrusage(RUSAGE_SELF, &ru);
	double cpu = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6 +
		     ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
	printf("SUMMARY sensor=%s frames=%d elapsed_s=%.3f fps=%.2f span_fps=%.2f seq=%u..%u gaps=%d timeouts=%d "
	       "dt_ms_avg=%.2f min=%.2f max=%.2f stats=%d stats_skipped=%d ae_updates=%d cpu_s=%.2f final_shutter=%d final_framelen=%d final_gain=%.3fx\n",
	       s.name, frames, elapsed, elapsed > 0 ? frames / elapsed : 0,
	       span > 0 ? (frames - 1) / span : 0, first_seq, last_seq, gaps, timeouts,
	       dt_count ? dt_sum / dt_count * 1000.0 : 0,
	       dt_count ? dt_min * 1000.0 : 0, dt_count ? dt_max * 1000.0 : 0,
	       stats_count, stats_skipped, ae_updates, cpu, s.shutter, s.shutter + 16, sensor_gain(&s));
	return frames > 0 ? 0 : 2;
}
