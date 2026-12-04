#include "game/collision.h"

#include <nds.h>

#include "engine/types.h"
#include "game/collision_internal.h"
#include "game/collision_types.h"
#include "game/debugopts.h"
#include "mem/budget.h"
#include "render/overlay.h"

namespace col {

using namespace internal;

static constexpr int DBG_SLOT = 12;
static const Near* s_near;
static int s_numNear;

struct DbgCtx {
	int32_t o[3];
	float px, py, pz;
	int order[mem::budget::COL_NEAR_MAX];
	int count, maxFaces;
	bool ground;
	float gx, gy, gz;
};

static void instanceMatrix(const DbgCtx& d, const Near& n) {
	MATRIX_RESTORE = DBG_SLOT;
	for (int k = 0; k < 3; k++) {
		MATRIX_MULT4x3 = (s32)n.r[k * 3] * 32;
		MATRIX_MULT4x3 = (s32)n.r[k * 3 + 2] * 32;
		MATRIX_MULT4x3 = -(s32)n.r[k * 3 + 1] * 32;
	}
	MATRIX_MULT4x3 = n.pos[0] - d.o[0];
	MATRIX_MULT4x3 = n.pos[2] - d.o[2];
	MATRIX_MULT4x3 = d.o[1] - n.pos[1];
}

static inline void vtx(int32_t x, int32_t y, int32_t z) {
	GFX_VERTEX16 = (u32)(u16)(s16)x | ((u32)(u16)(s16)y << 16);
	GFX_VERTEX16 = (u32)(u16)(s16)z;
}

static void emitDebug(void* ctx) {
	DbgCtx& d = *(DbgCtx*)ctx;
	const int32_t range = dbg::opts.colRange * 128;
	const int32_t pw[3] = { (int32_t)(d.px * 128.0f), (int32_t)(d.py * 128.0f),
	                        (int32_t)((d.pz + 1.0f) * 128.0f) };
	int faces = 0;
	overlay::polyFmt(0);
	for (int oi = 0; oi < d.count && faces < d.maxFaces; oi++) {
		const Near& n = s_near[d.order[oi]];
		const Model* c = n.c;
		int32_t P[3];
		toLocal(n, pw, P);
		const int32_t lo[3] = { P[0] - range, P[1] - range, P[2] - range };
		const int32_t hi[3] = { P[0] + range, P[1] + range, P[2] + range };
		if (!overlaps(c->bmin, c->bmax, lo, hi)) continue;
		const View v = view(c);
		instanceMatrix(d, n);
		glBegin(GL_TRIANGLES);
		forFaces(c, v, lo, hi, [&](const Face& f, const int16_t* const tri[3]) {
			if (faces >= d.maxFaces) return;
			const int32_t nz = worldNz(n, f.n);
			overlay::color(nz > WALL_NZ ? RGB15(6, 31, 8) : nz < -WALL_NZ ? RGB15(31, 6, 31) : RGB15(31, 18, 4));
			for (int k = 0; k < 3; k++) vtx(tri[k][0], tri[k][1], tri[k][2]);
			faces++;
		});
		glEnd();
		glBegin(GL_QUADS);
		overlay::color(RGB15(4, 28, 31));
		for (int bi = 0; bi < c->numBoxes && faces + 6 <= d.maxFaces; bi++) {
			const Box& b = v.box[bi];
			if (!overlaps(b.min, b.max, lo, hi)) continue;
			const int16_t* m0 = b.min;
			const int16_t* m1 = b.max;
			for (int k = 0; k < 3; k++) {
				const int u = (k + 1) % 3, w = (k + 2) % 3;
				const int16_t sides[2] = { m0[k], m1[k] };
				for (const int16_t side : sides) {
					int32_t q[4][3];
					const int16_t uu[4] = { m0[u], m1[u], m1[u], m0[u] };
					const int16_t ww[4] = { m0[w], m0[w], m1[w], m1[w] };
					for (int j = 0; j < 4; j++) {
						q[j][k] = side;
						q[j][u] = uu[j];
						q[j][w] = ww[j];
						vtx(q[j][0], q[j][1], q[j][2]);
					}
				}
			}
			faces += 6;
		}
		overlay::color(RGB15(8, 12, 31));
		for (int si = 0; si < c->numSpheres && faces + 3 <= d.maxFaces; si++) {
			const Sphere& sphere = v.sph[si];
			const int32_t r = sphere.r;
			for (int k = 0; k < 3; k++) {
				const int u = (k + 1) % 3;
				int32_t q[4][3];
				for (int j = 0; j < 4; j++) {
					q[j][0] = sphere.c[0]; q[j][1] = sphere.c[1]; q[j][2] = sphere.c[2];
				}
				q[0][k] += r; q[1][u] += r; q[2][k] -= r; q[3][u] -= r;
				for (int j = 0; j < 4; j++) vtx(q[j][0], q[j][1], q[j][2]);
			}
			faces += 3;
		}
		glEnd();
	}
	debugFaceCount((uint16_t)faces);

	MATRIX_RESTORE = DBG_SLOT;
	const float bx = d.px - (float)d.o[0] / 4096.0f, by = d.py - (float)d.o[1] / 4096.0f,
	            bz = d.pz - (float)d.o[2] / 4096.0f;
	auto gl = [&](float x, float y, float z) { vtx(floattov16(x), floattov16(z), floattov16(-y)); };
	glBegin(GL_QUADS);
	overlay::color(RGB15(22, 16, 31));
	const float r = PED_RADIUS;
	for (const float hz : PED_SPHERE_Z) {
		const float cz = bz + hz;
		gl(bx + r, by, cz); gl(bx, by + r, cz); gl(bx - r, by, cz); gl(bx, by - r, cz);
		gl(bx + r, by, cz); gl(bx, by, cz + r); gl(bx - r, by, cz); gl(bx, by, cz - r);
	}
	glEnd();
	if (d.ground) {
		const float gx = d.gx - (float)d.o[0] / 4096.0f, gy = d.gy - (float)d.o[1] / 4096.0f,
		            gz = d.gz - (float)d.o[2] / 4096.0f, k = 0.25f;
		overlay::polyFmt(31);
		glBegin(GL_TRIANGLES);
		overlay::color(RGB15(31, 31, 31));
		gl(gx - k, gy, gz); gl(gx + k, gy, gz); gl(gx + k, gy, gz);
		gl(gx, gy - k, gz); gl(gx, gy + k, gz); gl(gx, gy + k, gz);
		glEnd();
	}
}

void drawDebug(float originX, float originY, float originZ, float px, float py, float pz) {
	if (!dbg::opts.collision) return;
	s_near = debugNear(s_numNear);
	if (!s_near) return;
	static DbgCtx d;
	d.o[0] = (int32_t)(originX * 4096.0f);
	d.o[1] = (int32_t)(originY * 4096.0f);
	d.o[2] = (int32_t)(originZ * 4096.0f);
	d.px = px;
	d.py = py;
	d.pz = pz;
	d.count = s_numNear;
	for (int i = 0; i < s_numNear; i++) {
		int j = i;
		while (j > 0 && s_near[d.order[j - 1]].dist > s_near[i].dist) {
			d.order[j] = d.order[j - 1];
			j--;
		}
		d.order[j] = i;
	}
	d.maxFaces = dbg::opts.colPolys / (dbg::opts.colOutline ? 5 : 1);
	Hit h;
	d.ground = groundAt(px, py, pz + 0.5f, pz - 30.0f, h);
	d.gx = h.x;
	d.gy = h.y;
	d.gz = h.z;
	glStoreMatrix(DBG_SLOT);
	overlay::draw(emitDebug, &d, dbg::opts.colOutline);
	MATRIX_RESTORE = DBG_SLOT;
}

}
