#include "game/waterlevel.h"

#include <nds.h>

#include "game/debugopts.h"
#include "game/timecycle.h"

namespace water {

static constexpr int WATER_POLY_ID = 22;

void draw(float ox, float oy, float oz, float ex, float ey) {
	if (!dbg::opts.water || !available()) return;
	const timecycle::Colours& tc = timecycle::current();
	const int32_t view = (dbg::opts.fogView + 20) * 128;
	const int32_t cx = (int32_t)(ex * 128.0f), cy = (int32_t)(ey * 128.0f);
	int alpha = tc.waterA >> 3;
	if (alpha < 12) alpha = 12;
	if (alpha > 26) alpha = 26;
	bool begun = false;
	int count;
	const vehdata::WaterPolygon* poly = polygons(count);
	const Bounds* box = bounds();
	for (int i = 0; i < count; i++) {
		const vehdata::WaterPolygon& p = poly[i];
		const Bounds& b = box[i];
		if (!(p.flags & 1) || b.x1 < cx - view || b.x0 > cx + view || b.y1 < cy - view || b.y0 > cy + view) continue;
		if (!begun) {
			begun = true;
			glPushMatrix();
			glScalef(32.0f, 32.0f, 32.0f);
			glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(WATER_POLY_ID) | POLY_FOG);
			glBindTexture(GL_TEXTURE_2D, 0);
			glColor3b(tc.waterR, tc.waterG, tc.waterB);
			glBegin(GL_QUADS);
		}
		const float x0 = (float)(b.x0 > cx - view ? b.x0 : cx - view) / 128.0f - ox;
		const float x1 = (float)(b.x1 < cx + view ? b.x1 : cx + view) / 128.0f - ox;
		const float y0 = (float)(b.y0 > cy - view ? b.y0 : cy - view) / 128.0f - oy;
		const float y1 = (float)(b.y1 < cy + view ? b.y1 : cy + view) / 128.0f - oy;
		const float z = (float)(p.z[0] + p.z[1] + p.z[2] + (p.numVerts == 4 ? p.z[3] : p.z[0])) / 400.0f - oz;
		const float k = 1.0f / 32.0f;
		const v16 gz = floattov16(z * k);
		glVertex3v16(floattov16(x0 * k), gz, floattov16(-y0 * k));
		glVertex3v16(floattov16(x1 * k), gz, floattov16(-y0 * k));
		glVertex3v16(floattov16(x1 * k), gz, floattov16(-y1 * k));
		glVertex3v16(floattov16(x0 * k), gz, floattov16(-y1 * k));
	}
	if (begun) {
		glEnd();
		glPopMatrix(1);
		glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK);
	}
}

}
