#include "game/entryexits.h"

#include <nds.h>

#include "render/sprite2d.h"

namespace entryexits {

void drawMarker(float originX, float originY, float originZ) {
	Marker markerPos;
	if (!marker(markerPos)) return;
	glPushMatrix();
	glTranslatef(markerPos.x - originX, markerPos.z - originZ, originY - markerPos.y);
	glBindTexture(0, 0);
	glPolyFmt(POLY_ALPHA(11) | POLY_CULL_BACK);
	glColor(RGB15(31, 27, 0));
	glBegin(GL_QUADS);
	for (int a = 0; a < 8; a++) {
		const int t0 = a * 4096, t1 = (a + 1) * 4096;
		const v16 x0 = (v16)(sinLerp(t0) / 2), z0 = (v16)(cosLerp(t0) / 2);
		const v16 x1 = (v16)(sinLerp(t1) / 2), z1 = (v16)(cosLerp(t1) / 2);
		glVertex3v16(x0, 0, z0);
		glVertex3v16(x1, 0, z1);
		glVertex3v16(x1, floattov16(1.2f), z1);
		glVertex3v16(x0, floattov16(1.2f), z0);
	}
	glEnd();
	glEnable(GL_TEXTURE_2D);
	glPopMatrix(1);
}

void drawFade() {
	const int alpha = fadeAlpha();
	if (alpha < 0) return;
	sprite::beginFrame();
	sprite::alpha(alpha);
	sprite::rect({ 0, 0, 640, 480 }, { 0, 0, 0 });
	sprite::endFrame();
}

}
