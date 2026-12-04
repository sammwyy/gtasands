#include "game/skidmarks.h"

#include <nds.h>

#include "game/debugopts.h"
#include "platform/uptime.h"

namespace skid {

static constexpr int MAX_POLYS = 140;
static constexpr float DRAW_RANGE = 60.0f;
static constexpr int SKID_POLY_ID = 23;

bool enabled() { return dbg::opts.skidmarks; }

void draw(float ox, float oy, float oz) {
	reportDrawnPolys(0);
	if (!enabled()) return;
	const uint32_t t = uptime::milliseconds();
	static const u8 k_col[4][3] = { { 0, 0, 0 }, { 45, 31, 4 }, { 69, 69, 61 }, { 32, 0, 0 } };
	bool begun = false;
	int drawn = 0;
	const Mark* all = marks();
	for (int index = 0; index < MAX_MARKS; index++) {
		const Mark& m = all[index];
		if (m.state == INACTIVE || !m.numParts || drawn + m.numParts > MAX_POLYS) continue;
		const float cx = m.pos[m.numParts / 2][0] - ox, cy = m.pos[m.numParts / 2][1] - oy;
		if (cx * cx + cy * cy > DRAW_RANGE * DRAW_RANGE) continue;
		int a = 255;
		if (m.state == DISAPPEARING && t >= m.fadeMs)
			a = m.goneMs > m.fadeMs ? (int)(255u * (m.goneMs - t) / (m.goneMs - m.fadeMs)) : 0;
		a >>= 4;
		if (a < 1) continue;
		if (!begun) {
			begun = true;
			glPushMatrix();
			glScalef(16.0f, 16.0f, 16.0f);
			glBindTexture(GL_TEXTURE_2D, 0);
		}
		glPolyFmt(POLY_ALPHA(a) | POLY_CULL_NONE | POLY_ID(SKID_POLY_ID) | POLY_FOG);
		const u8* c = k_col[m.type & 3];
		glColor3b(c[0], c[1], c[2]);
		glBegin(GL_QUAD_STRIP);
		const float k = 1.0f / 16.0f;
		for (int i = 0; i <= m.numParts; i++) {
			const float* p = m.pos[i];
			const float x = p[0] - ox, y = p[1] - oy, z = p[2] - oz + 0.06f;
			const float sx = m.dir[i][0], sy = m.dir[i][1];
			glVertex3v16(floattov16((x + sx) * k), floattov16(z * k), floattov16(-(y + sy) * k));
			glVertex3v16(floattov16((x - sx) * k), floattov16(z * k), floattov16(-(y - sy) * k));
		}
		glEnd();
		drawn += m.numParts;
	}
	if (begun) {
		glPopMatrix(1);
		glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK);
	}
	reportDrawnPolys(drawn);
}

}
