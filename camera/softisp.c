// SPDX-License-Identifier: GPL-2.0
/*
 * Minimal software ISP for SM-T220 camera frames in MediaTek MTISP packed
 * RAW10 (little-endian contiguous 10-bit stream — NOT MIPI 4-in-5 packing).
 *
 * Usage:
 *   softisp in.raw out.ppm width height [key=value ...]
 *   softisp --stats in.raw width height
 *
 * Keys: pattern=RGGB|GRBG|BGGR|GBRG  bl=64  awb=auto|gray|white|r,g,b
 *       sat=1.15  gamma=2.2  denoise=1.0  lo=0.5  hi=99.5  gain=1.0
 *       contrast=1.0  awb_strength=1.0
 *       unsharp=amount[,radius]  sharpen=amount (alias, radius 1.0)
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int g_cfa[2][2]; /* 0=R, 1=G, 2=B */

static void set_pattern(const char *p)
{
	static const struct { const char *n; int c[4]; } tab[] = {
		{ "RGGB", { 0, 1, 1, 2 } }, { "GRBG", { 1, 0, 2, 1 } },
		{ "BGGR", { 2, 1, 1, 0 } }, { "GBRG", { 1, 2, 0, 1 } },
	};
	for (unsigned i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
		if (!strcasecmp(p, tab[i].n)) {
			g_cfa[0][0] = tab[i].c[0]; g_cfa[0][1] = tab[i].c[1];
			g_cfa[1][0] = tab[i].c[2]; g_cfa[1][1] = tab[i].c[3];
			return;
		}
	fprintf(stderr, "unknown pattern %s\n", p);
	exit(1);
}

static uint16_t *read_mtisp(const char *path, int W, int H)
{
	size_t npix = (size_t)W * H, nbytes = (npix * 10 + 7) / 8;
	FILE *f = fopen(path, "rb");
	uint8_t *d;
	uint16_t *p;
	uint32_t acc = 0;
	int nb = 0;
	size_t oi = 0;

	if (!f) { perror(path); exit(1); }
	d = malloc(nbytes);
	if (fread(d, 1, nbytes, f) != nbytes) {
		fprintf(stderr, "%s: short read\n", path); exit(1);
	}
	fclose(f);
	p = malloc(npix * sizeof(*p));
	for (size_t i = 0; i < nbytes && oi < npix; i++) {
		acc |= (uint32_t)d[i] << nb; nb += 8;
		while (nb >= 10 && oi < npix) {
			p[oi++] = acc & 1023; acc >>= 10; nb -= 10;
		}
	}
	free(d);
	return p;
}

static int cmpd(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;
	return (x > y) - (x < y);
}

static double percentile(double *v, size_t n, double p)
{
	size_t i = (size_t)(p * (double)(n - 1) + 0.5);
	if (i >= n) i = n - 1;
	return v[i];
}

/* Malvar-He-Cutler demosaic on black-subtracted raw. */
static void demosaic(const float *raw, int W, int H, float *R, float *G, float *B)
{
	int PW = W + 4, PH = H + 4;
	float *p = malloc((size_t)PW * PH * sizeof(float));
	for (int y = 0; y < PH; y++) {
		int sy = y - 2; if (sy < 0) sy = 0; if (sy >= H) sy = H - 1;
		for (int x = 0; x < PW; x++) {
			int sx = x - 2; if (sx < 0) sx = 0; if (sx >= W) sx = W - 1;
			p[(size_t)y * PW + x] = raw[(size_t)sy * W + sx];
		}
	}
#define AT(dy, dx) p[(size_t)(y + 2 + (dy)) * PW + (x + 2 + (dx))]
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			int c = g_cfa[y & 1][x & 1];
			size_t o = (size_t)y * W + x;
			float v = AT(0, 0);
			if (c == 1) {
				int ch = g_cfa[y & 1][(x + 1) & 1]; /* color left/right */
				float diag = AT(-1, -1) + AT(-1, 1) + AT(1, -1) + AT(1, 1);
				float ch_h = (0.5f * (AT(0, -2) + AT(0, 2))
					      - (AT(-2, 0) + AT(2, 0))
					      - diag
					      + 4.0f * (AT(0, -1) + AT(0, 1)) + 5.0f * v) / 8.0f;
				float ch_v = (0.5f * (AT(-2, 0) + AT(2, 0))
					      - (AT(0, -2) + AT(0, 2))
					      - diag
					      + 4.0f * (AT(-1, 0) + AT(1, 0)) + 5.0f * v) / 8.0f;
				float r = (ch == 0) ? ch_h : ch_v;
				float b = (ch == 2) ? ch_h : ch_v;
				R[o] = r; G[o] = v; B[o] = b;
			} else {
				float g = (4.0f * v
					   + 2.0f * (AT(-1, 0) + AT(1, 0) + AT(0, -1) + AT(0, 1))
					   - (AT(-2, 0) + AT(2, 0) + AT(0, -2) + AT(0, 2))) / 8.0f;
				float other = (6.0f * v
					       + 2.0f * (AT(-1, -1) + AT(-1, 1) + AT(1, -1) + AT(1, 1))
					       - 1.5f * (AT(-2, 0) + AT(2, 0) + AT(0, -2) + AT(0, 2))) / 8.0f;
				if (c == 0) { R[o] = v; G[o] = g; B[o] = other; }
				else { B[o] = v; G[o] = g; R[o] = other; }
			}
		}
	}
#undef AT
	free(p);
}

/* Joint-bilateral Y/Cb/Cr denoise: luma 5x5 bilateral, chroma guided by luma. */
static void denoise_ycbcr(float *R, float *G, float *B, int W, int H,
			  float range_sigma, int do_luma)
{
	size_t n = (size_t)W * H;
	float *Y = malloc(n * sizeof(float)), *Cb = malloc(n * sizeof(float)), *Cr = malloc(n * sizeof(float));
	float *Yd = malloc(n * sizeof(float)), *Cbd = malloc(n * sizeof(float)), *Crd = malloc(n * sizeof(float));
	for (size_t i = 0; i < n; i++) {
		Y[i] = 0.299f * R[i] + 0.587f * G[i] + 0.114f * B[i];
		Cb[i] = B[i] - Y[i]; Cr[i] = R[i] - Y[i];
	}
	float rs2 = 2.0f * range_sigma * range_sigma;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			size_t o = (size_t)y * W + x;
			float y0 = Y[o], swy = 0, sy = 0, swc = 0, scb = 0, scr = 0;
			for (int dy = -2; dy <= 2; dy++) {
				int yy = y + dy; if (yy < 0) yy = 0; if (yy >= H) yy = H - 1;
				for (int dx = -2; dx <= 2; dx++) {
					int xx = x + dx; if (xx < 0) xx = 0; if (xx >= W) xx = W - 1;
					size_t q = (size_t)yy * W + xx;
					float d = Y[q] - y0;
					float rw = expf(-d * d / rs2);
					float wy = rw * expf(-(dx * dx + dy * dy) / (2.0f * 1.2f * 1.2f));
					float wc = rw * expf(-(dx * dx + dy * dy) / (2.0f * 2.0f * 2.0f));
					swy += wy; sy += wy * Y[q];
					swc += wc; scb += wc * Cb[q]; scr += wc * Cr[q];
				}
			}
			Yd[o] = do_luma ? sy / swy : y0;
			Cbd[o] = scb / swc; Crd[o] = scr / swc;
		}
	}
	for (size_t i = 0; i < n; i++) {
		float yv = Yd[i], cb = Cbd[i], cr = Crd[i];
		R[i] = yv + cr;
		B[i] = yv + cb;
		G[i] = (yv - 0.299f * R[i] - 0.114f * B[i]) / 0.587f;
	}
	free(Y); free(Cb); free(Cr); free(Yd); free(Cbd); free(Crd);
}

static void write_ppm(const char *path, int W, int H, const uint8_t *rgb)
{
	FILE *f = fopen(path, "wb");
	if (!f) { perror(path); exit(1); }
	fprintf(f, "P6\n%d %d\n255\n", W, H);
	fwrite(rgb, 1, (size_t)W * H * 3, f);
	fclose(f);
}

int main(int argc, char **argv)
{
	if (argc < 4) {
		fprintf(stderr, "usage: %s in.raw out.ppm W H [key=val...]\n"
			"       %s --stats in.raw W H\n", argv[0], argv[0]);
		return 1;
	}
	int stats = !strcmp(argv[1], "--stats");
	const char *inpath = stats ? argv[2] : argv[1];
	const char *outpath = stats ? NULL : argv[2];
	int W = atoi(argv[3]), H = atoi(argv[4]);
	int argi = 5;

	int bl = 64;
	double sat = 1.15, gamma = 2.2, denoise = 1.0, lo_pct = 0.5, hi_pct = 99.5;
	double gain = 1.0, awb_strength = 1.0, contrast = 1.0;
	double wb_manual[3] = { 0, 0, 0 };
	int awb_white = 0;
	double unsharp_amount = 0.0, unsharp_radius = 1.0;
	char pattern[16] = "RGGB";
	for (int i = argi; i < argc; i++) {
		char k[32], v[128];
		if (sscanf(argv[i], "%31[^=]=%127s", k, v) != 2) continue;
		if (!strcmp(k, "pattern")) snprintf(pattern, sizeof pattern, "%s", v);
		else if (!strcmp(k, "bl")) bl = atoi(v);
		else if (!strcmp(k, "sat")) sat = atof(v);
		else if (!strcmp(k, "gamma")) gamma = atof(v);
		else if (!strcmp(k, "denoise")) denoise = atof(v);
		else if (!strcmp(k, "lo")) lo_pct = atof(v);
		else if (!strcmp(k, "hi")) hi_pct = atof(v);
		else if (!strcmp(k, "contrast")) contrast = atof(v);
		else if (!strcmp(k, "gain")) gain = atof(v);
		else if (!strcmp(k, "awb_strength")) awb_strength = atof(v);
		else if (!strcmp(k, "unsharp")) {
			char *comma = strchr(v, ',');
			unsharp_amount = atof(v);
			if (comma) unsharp_radius = atof(comma + 1);
		} else if (!strcmp(k, "sharpen")) {
			unsharp_amount = atof(v);
		} else if (!strcmp(k, "awb")) {
			if (!strcmp(v, "white")) awb_white = 1;
			else if (!strcmp(v, "auto") || !strcmp(v, "gray")) awb_white = 0;
			else if (sscanf(v, "%lf,%lf,%lf", &wb_manual[0], &wb_manual[1], &wb_manual[2]) != 3) {
				fprintf(stderr, "bad awb=%s\n", v); return 1;
			}
		}
	}
	set_pattern(pattern);

	uint16_t *pix = read_mtisp(inpath, W, H);
	size_t n = (size_t)W * H;
	int maxsig = 1023 - bl;
	float *raw = malloc(n * sizeof(float));
	for (size_t i = 0; i < n; i++) {
		int v = (int)pix[i] - bl;
		raw[i] = v < 0 ? 0.0f : (float)v;
	}

	/* raw stats for AE */
	if (stats) {
		double *rv = malloc(n * sizeof(double));
		long clip = 0, dark = 0;
		double sraw = 0;
		double cm[2][2] = { { 0 } }; long cc[2][2] = { { 0 } };
		for (size_t i = 0; i < n; i++) {
			rv[i] = pix[i];
			sraw += pix[i];
			if (pix[i] >= 1000) clip++;
			if (pix[i] <= bl) dark++;
		}
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++) {
				cm[y & 1][x & 1] += raw[(size_t)y * W + x]; cc[y & 1][x & 1]++;
			}
		qsort(rv, n, sizeof(double), cmpd);
		printf("RAW mean=%.2f p1=%.0f p50=%.0f p90=%.0f p99=%.0f p99.9=%.0f max=%.0f clip=%.4f dark=%.3f\n",
		       sraw / n, percentile(rv, n, .01), percentile(rv, n, .5),
		       percentile(rv, n, .9), percentile(rv, n, .99), percentile(rv, n, .999),
		       rv[n - 1], (double)clip / n, (double)dark / n);
		printf("PHASE_BL (y,x): (0,0)=%.2f (0,1)=%.2f (1,0)=%.2f (1,1)=%.2f\n",
		       cm[0][0] / cc[0][0], cm[0][1] / cc[0][1],
		       cm[1][0] / cc[1][0], cm[1][1] / cc[1][1]);
		free(rv);
	}
	free(pix);

	/* raw noise sigma estimate (same-color horizontal second difference) */
	double raw_sigma = 0;
	{
		double sum = 0; size_t cnt = 0;
		for (int y = 2; y < H - 2; y += 2)
			for (int x = 4; x < W - 4; x += 2) {
				double d = raw[(size_t)y * W + x] -
					   0.5 * (raw[(size_t)y * W + x - 2] + raw[(size_t)y * W + x + 2]);
				sum += fabs(d); cnt++;
			}
		raw_sigma = sum / cnt / 0.6745 / 0.7071;
		if (stats) printf("RAW noise_sigma=%.2f\n", raw_sigma);
	}

	/* bad pixel correction */
	{
		float *tmp = malloc(n * sizeof(float));
		memcpy(tmp, raw, n * sizeof(float));
		for (int y = 2; y < H - 2; y++)
			for (int x = 2; x < W - 2; x++) {
				float nb[4] = {
					raw[(size_t)(y - 2) * W + x], raw[(size_t)(y + 2) * W + x],
					raw[(size_t)y * W + x - 2], raw[(size_t)y * W + x + 2]
				};
				for (int a = 0; a < 4; a++) for (int b = a + 1; b < 4; b++)
					if (nb[b] < nb[a]) { float t = nb[a]; nb[a] = nb[b]; nb[b] = t; }
				float med = 0.5f * (nb[1] + nb[2]);
				float v = raw[(size_t)y * W + x];
				if (fabsf(v - med) > 40.0f + 0.5f * med) tmp[(size_t)y * W + x] = med;
			}
		memcpy(raw, tmp, n * sizeof(float));
		free(tmp);
	}

	float *R = malloc(n * sizeof(float)), *G = malloc(n * sizeof(float)), *B = malloc(n * sizeof(float));
	demosaic(raw, W, H, R, G, B);

	/* AWB */
	double gr = 1, gg = 1, gb = 1, meanR = 0, meanG = 0, meanB = 0;
	long mc = 0;
	{
		double cutoff_hi = 0.97 * maxsig;
		if (wb_manual[0] > 0) {
			gr = wb_manual[0]; gg = wb_manual[1]; gb = wb_manual[2];
		} else {
			double thr = 0;
			if (awb_white) {
				size_t hn = 0;
				double *lum = malloc(n * sizeof(double));
				for (size_t i = 0; i < n; i++) {
					if (R[i] > cutoff_hi || G[i] > cutoff_hi || B[i] > cutoff_hi) continue;
					lum[hn++] = 0.299 * R[i] + 0.587 * G[i] + 0.114 * B[i];
				}
				qsort(lum, hn, sizeof(double), cmpd);
				thr = percentile(lum, hn, 0.90);
				free(lum);
			}
			for (size_t i = 0; i < n; i++) {
				if (R[i] > cutoff_hi || G[i] > cutoff_hi || B[i] > cutoff_hi) continue;
				double y = 0.299 * R[i] + 0.587 * G[i] + 0.114 * B[i];
				if (y < 1.0 || y < thr) continue;
				meanR += R[i]; meanG += G[i]; meanB += B[i]; mc++;
			}
			if (mc > 0) {
				meanR /= mc; meanG /= mc; meanB /= mc;
				if (meanR > 0.1) gr = pow(meanG / meanR, awb_strength);
				if (meanB > 0.1) gb = pow(meanG / meanB, awb_strength);
				if (gr < 0.4) gr = 0.4; if (gr > 4.0) gr = 4.0;
				if (gb < 0.4) gb = 0.4; if (gb > 4.0) gb = 4.0;
			}
		}
		for (size_t i = 0; i < n; i++) { R[i] *= (float)gr; B[i] *= (float)gb; G[i] *= (float)gg; }
	}
	if (stats) {
		printf("pattern=%s bl=%d maxsig=%d\n", pattern, bl, maxsig);
		printf("awb_means=%.2f,%.2f,%.2f n=%ld awb_gains=%.4f,%.4f,%.4f\n",
		       meanR, meanG, meanB, mc, gr, gg, gb);
		double *ys = malloc(n * sizeof(double));
		for (size_t i = 0; i < n; i++) ys[i] = 0.299 * R[i] + 0.587 * G[i] + 0.114 * B[i];
		qsort(ys, n, sizeof(double), cmpd);
		printf("Y p0.1=%.1f p1=%.1f p5=%.1f p50=%.1f p95=%.1f p99=%.1f p99.9=%.1f\n",
		       percentile(ys, n, .001), percentile(ys, n, .01), percentile(ys, n, .05),
		       percentile(ys, n, .50), percentile(ys, n, .95), percentile(ys, n, .99),
		       percentile(ys, n, .999));
		free(ys);
		free(raw); free(R); free(G); free(B);
		return 0;
	}

	/* denoise */
	if (denoise > 0.0) {
		double rs = denoise * 2.2 * raw_sigma * (gr + gb) * 0.5 + 0.6;
		denoise_ycbcr(R, G, B, W, H, (float)rs, 1);
	}
	for (size_t i = 0; i < n; i++) {
		if (R[i] < 0) R[i] = 0; if (G[i] < 0) G[i] = 0; if (B[i] < 0) B[i] = 0;
	}

	/* saturation */
	if (sat != 1.0) {
		for (size_t i = 0; i < n; i++) {
			float y = 0.299f * R[i] + 0.587f * G[i] + 0.114f * B[i];
			R[i] = y + (float)sat * (R[i] - y);
			G[i] = y + (float)sat * (G[i] - y);
			B[i] = y + (float)sat * (B[i] - y);
		}
	}

	/* tone: luma percentile stretch + gamma (+contrast), colour preserving */
	double *ys = malloc(n * sizeof(double));
	for (size_t i = 0; i < n; i++) ys[i] = 0.299 * R[i] + 0.587 * G[i] + 0.114 * B[i];
	qsort(ys, n, sizeof(double), cmpd);
	double lo = percentile(ys, n, lo_pct / 100.0);
	double hi = percentile(ys, n, hi_pct / 100.0);
	free(ys);
	if (hi - lo < 4.0) hi = lo + 4.0;
	uint8_t *out = malloc(n * 3);
	for (size_t i = 0; i < n; i++) {
		double y = 0.299 * R[i] + 0.587 * G[i] + 0.114 * B[i];
		double yn = (y - lo) / (hi - lo);
		if (yn < 0) yn = 0; if (yn > 1) yn = 1;
		double yt = pow(yn, contrast / gamma) * gain;
		double k = (y > 1e-3) ? (yt * 255.0) / y : 0.0;
		double rr = R[i] * k, gg2 = G[i] * k, bb = B[i] * k;
		if (rr < 0) rr = 0; if (rr > 255) rr = 255;
		if (gg2 < 0) gg2 = 0; if (gg2 > 255) gg2 = 255;
		if (bb < 0) bb = 0; if (bb > 255) bb = 255;
		out[i * 3] = (uint8_t)(rr + 0.5);
		out[i * 3 + 1] = (uint8_t)(gg2 + 0.5);
		out[i * 3 + 2] = (uint8_t)(bb + 0.5);
	}
	/* Optional luma unsharp mask on the tone-mapped RGB (colour-preserving). */
	if (unsharp_amount <= 0.0) write_ppm(outpath, W, H, out);
	if (unsharp_amount > 0.0) {
		if (unsharp_radius < 0.3) unsharp_radius = 0.3;
		if (unsharp_radius > 4.0) unsharp_radius = 4.0;
		int rad = (int)(unsharp_radius * 2.0 + 0.5);
		if (rad < 1) rad = 1;
		if (rad > 8) rad = 8;
		float *k = malloc((rad * 2 + 1) * sizeof(float));
		float ksum = 0;
		for (int i = -rad; i <= rad; i++) {
			k[i + rad] = expf(-(float)(i * i) / (2.0f * unsharp_radius * unsharp_radius));
			ksum += k[i + rad];
		}
		for (int i = 0; i < rad * 2 + 1; i++) k[i] /= ksum;
		float *Y = malloc(n * sizeof(float));
		float *T = malloc(n * sizeof(float));
		for (size_t i = 0; i < n; i++)
			Y[i] = 0.299f * out[i * 3] + 0.587f * out[i * 3 + 1] + 0.114f * out[i * 3 + 2];
		/* horizontal pass */
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				float acc = 0;
				for (int j = -rad; j <= rad; j++) {
					int xx = x + j;
					if (xx < 0) xx = 0; if (xx >= W) xx = W - 1;
					acc += Y[(size_t)y * W + xx] * k[j + rad];
				}
				T[(size_t)y * W + x] = acc;
			}
		}
		/* vertical pass -> blur, then add amount * (Y - blur) to RGB */
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				float blur = 0;
				for (int j = -rad; j <= rad; j++) {
					int yy = y + j;
					if (yy < 0) yy = 0; if (yy >= H) yy = H - 1;
					blur += T[(size_t)yy * W + x] * k[j + rad];
				}
				size_t i = (size_t)y * W + x;
				float delta = (Y[i] - blur) * (float)unsharp_amount;
				for (int c = 0; c < 3; c++) {
					float v = out[i * 3 + c] + delta;
					if (v < 0) v = 0; if (v > 255) v = 255;
					out[i * 3 + c] = (uint8_t)(v + 0.5f);
				}
			}
		}
		free(k); free(Y); free(T);
		/* rewrite ppm with sharpened data */
		write_ppm(outpath, W, H, out);
	}
	free(out); free(raw); free(R); free(G); free(B);
	return 0;
}
