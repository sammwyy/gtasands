#include "render/renderer.h"

#include <nds.h>
#include <math.h>

#include "game/cj.h"
#include "game/collision.h"
#include "game/cutscene.h"
#include "game/entryexits.h"
#include "game/debugopts.h"
#include "game/pedmodel.h"
#include "game/peds.h"
#include "game/player.h"
#include "game/scm_host.h"
#include "game/timecycle.h"
#include "game/trig.h"
#include "game/vehicle.h"
#include "game/weaponmodel.h"
#include "game/weather.h"
#include "game/world.h"
#include "platform/video.h"
#include "render/sky.h"

namespace renderer {

// timecycle::worldLight for the placeholder geometry (u8 multiplier per channel)
static u8 s_lr = 255, s_lg = 255, s_lb = 255;
static inline u16 lit(int r5, int g5, int b5) { return RGB15(r5 * s_lr >> 8, g5 * s_lg >> 8, b5 * s_lb >> 8); }

// --- world geometry ---------------------------------------------------------
// Everything is emitted in player-local space: DS matrix registers are s20.12
// (+-2048), so absolute SA coords (~2500) overflow and clip the whole frame.
// The view transform only sees deltas, which stay tiny.

static void cellQuad(int cx, int cz, u16 color) {
	// CCW when seen from +y (above) so backface culling keeps it
	glColor(color);
	glTexCoord2t16(0, 0);
	glVertex3v16(inttov16(cx), 0, inttov16(cz));
	glVertex3v16(inttov16(cx), 0, inttov16(cz + 1));
	glVertex3v16(inttov16(cx + 1), 0, inttov16(cz + 1));
	glVertex3v16(inttov16(cx + 1), 0, inttov16(cz));
}

// A placeholder landmark: world-anchored box so motion reads. cx/cy are
// player-local SA deltas, s = half size, hgt = height. Vertices are emitted
// relative to the current anchor (adx, adz) at 1/8 of the scale(8) matrix.
static void box(float cx, float cy, float s, float hgt, float adx, float adz) {
	const float x0 = (cx - s - adx) * 0.125f, x1 = (cx + s - adx) * 0.125f;
	const float z0 = (-cy - s - adz) * 0.125f, z1 = (-cy + s - adz) * 0.125f; // SA y -> GL -z
	const float t = hgt * 0.125f;
	if (x1 < -7.5f || x0 > 7.5f || z1 < -7.5f || z0 > 7.5f) return; // outside v16 range
	glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
	glBegin(GL_QUADS);
	glColor(lit(18, 17, 15));
	glTexCoord2t16(0, 0);
	glVertex3v16(floattov16(x0), 0, floattov16(z1)); glVertex3v16(floattov16(x1), 0, floattov16(z1));
	glVertex3v16(floattov16(x1), floattov16(t), floattov16(z1)); glVertex3v16(floattov16(x0), floattov16(t), floattov16(z1));
	glVertex3v16(floattov16(x1), 0, floattov16(z0)); glVertex3v16(floattov16(x0), 0, floattov16(z0));
	glVertex3v16(floattov16(x0), floattov16(t), floattov16(z0)); glVertex3v16(floattov16(x1), floattov16(t), floattov16(z0));
	glColor(lit(13, 12, 11));
	glVertex3v16(floattov16(x1), 0, floattov16(z1)); glVertex3v16(floattov16(x1), 0, floattov16(z0));
	glVertex3v16(floattov16(x1), floattov16(t), floattov16(z0)); glVertex3v16(floattov16(x1), floattov16(t), floattov16(z1));
	glVertex3v16(floattov16(x0), 0, floattov16(z0)); glVertex3v16(floattov16(x0), 0, floattov16(z1));
	glVertex3v16(floattov16(x0), floattov16(t), floattov16(z1)); glVertex3v16(floattov16(x0), floattov16(t), floattov16(z0));
	glColor(lit(25, 23, 21));
	glVertex3v16(floattov16(x0), floattov16(t), floattov16(z0)); glVertex3v16(floattov16(x1), floattov16(t), floattov16(z0));
	glVertex3v16(floattov16(x1), floattov16(t), floattov16(z1)); glVertex3v16(floattov16(x0), floattov16(t), floattov16(z1));
	glEnd();
	glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
}

void init() {
	glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK);
}

void draw() {
	const float px = player::g.x, py = player::g.y;
	float yaw = player::camYaw();
	float pitch = player::camPitch();

	// Cam-on-a-string: the eye sits on a sphere around CJ's chest. yaw 0 looks
	// north, so the eye is south of him (behind a north-facing ped). pitch is
	// radians above the horizon, positive looking down. Player-local space
	// keeps the view matrix inside the s20.12 range.
	const float dist = player::camDist(), lookH = player::camLookH();
	const float vz = player::viewZ();
	float sy, cy, sp, cp;
	trig::sincos(yaw, sy, cy);
	trig::sincos(pitch, sp, cp);
	const float horiz = cp * dist;
	float elx = sy * horiz;
	float ely = -cy * horiz;
	float eyeH = lookH + sp * dist;
	float eye[3], target[3], fovY = video::FOV_Y, rollDeg = 0.0f;
	const bool inCutscene = cutscene::view(eye, target, &fovY, &rollDeg);
	if (inCutscene) {
		elx = eye[0] - px;
		ely = eye[1] - py;
		eyeH = eye[2] - vz;
		const float dx = target[0] - eye[0], dy = target[1] - eye[1];
		yaw = atan2f(-dx, dy);
		pitch = atan2f(eye[2] - target[2], sqrtf(dx * dx + dy * dy));
	}

	const bool sniperZoom = !inCutscene && player::isSniperZoom();
	if (sniperZoom) {
		fovY = 22.0f;
		elx = 0.0f; ely = 0.0f; eyeH = 1.55f;
	}
	// sky first (constant far depth), it also latches the frame's fog/clear
	const sky::View view{ px + elx, py + ely, vz + eyeH, yaw, pitch };
	sky::draw(view);
	const bool customProj = (inCutscene || sniperZoom) && fabsf(fovY - video::FOV_Y) > 0.25f;
	if (customProj) {
		glMatrixMode(GL_PROJECTION);
		glLoadIdentity();
		gluPerspective(fovY, 256.0f / 192.0f, video::NEAR_PLANE, video::FAR_PLANE);
		glMatrixMode(GL_MODELVIEW);
	}
	timecycle::worldLight(s_lr, s_lg, s_lb);
	// wet ground reads darker (CWeather::WetRoads; road reflections not ported)
	const int wet = 256 - (int)(weather::g.wetRoads * 64.0f);
	s_lr = (u8)(s_lr * wet >> 8); s_lg = (u8)(s_lg * wet >> 8); s_lb = (u8)(s_lb * wet >> 8);
	u8 lr = 255, lg = 255, lb = 255;
	if (dbg::opts.pedLight) timecycle::pedLight(lr, lg, lb);
	cj::setLight(lr, lg, lb);
	pedmodel::setLight(lr, lg, lb);

	glLoadIdentity();
	if (rollDeg != 0.0f) glRotatef(rollDeg, 0.0f, 0.0f, 1.0f);
	glRotatef(pitch * 57.2958f, 1.0f, 0.0f, 0.0f);
	glRotatef(-yaw * 57.2958f, 0.0f, 1.0f, 0.0f);
	glTranslatef(-elx, -eyeH, ely);

	// world patch: anchor on the cell grid nearest the player, scale 8 -> one
	// emitted unit is one ground cell (8 SA units). Anchor delta stays small.
	const int ax = (int)floorf(px * 0.125f), ay = (int)floorf(py * 0.125f);
	const float adx = ax * 8.0f - px, adz = -(ay * 8.0f - py);
	s32 attached[12];
	if (cutscene::isOriginal()) cutscene::drawPlayer(px, py, vz);
	else if (sniperZoom || player::hiddenInVehicle() || (player::vehicleId() < 0 && player::camDist() < 1.35f)) {}
	else if (player::attachedMatrix(px, py, vz, attached)) cj::drawBasis(attached);
	else cj::draw(0.0f, 0.0f, player::g.z - vz, player::g.heading);
	// vehicles right after CJ (their own light0: the sun), then the map's budget
	if (world::area() == 0 || cutscene::active())
		veh::draw({ px, py, vz, px + elx, py + ely, vz + eyeH, yaw, pitch });
	cutscene::drawActors(px, py, vz);
	// debug collision overlay before the map: the map's polygon budget yields to it
	col::drawDebug(px, py, vz, px, py, player::g.z);

	// map after CJ: the polygon budget drops far map objects, never CJ.
	// light0 = world light (see world.cpp compile(): ambient * light colour)
	glLight(0, RGB15(s_lr >> 3, s_lg >> 3, s_lb >> 3), 0, floattov10(-0.99f), 0);
	const peds::View pedView = { px, py, vz, px + elx, py + ely, vz + eyeH, yaw, pitch };
	const int pedReserve = world::area() == 0 ? peds::reservePolys(pedView) : 0;
	world::draw({ px + elx, py + ely, vz + eyeH, yaw, pitch, px, py, vz, pedReserve });
	// peds after the vehicles (their own polygon budget, nearest first)
	if (world::area() == 0) peds::draw(pedView);
	weaponmodel::drawEffects(px, py, vz, yaw, pitch);
	scm_host::drawWorldEffects(px, py, vz);
	entryexits::drawMarker(px, py, vz);

	if (dbg::opts.ground || !world::ready()) {
		glPushMatrix();
		glTranslatef(adx, 0.0f, adz);
		glScalef(8.0f, 8.0f, 8.0f);
		glDisable(GL_TEXTURE_2D);
		glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK | POLY_FOG);
		glBegin(GL_QUADS);
		for (int i = -6; i < 6; i++)
			for (int j = -6; j < 6; j++) {
				const int cx = ax + i, cyi = ay + j;    // absolute cell coords (colour only)
				cellQuad(i, -j - 1, (cx + cyi) & 1 ? lit(9, 15, 7) : lit(10, 10, 11));
			}
		glEnd();
		box(2488.0f - px, -1674.0f - py, 1.5f, 6.0f, adx, adz);
		box(2502.0f - px, -1652.0f - py, 2.0f, 9.0f, adx, adz);
		box(2495.0f - px, -1640.0f - py, 1.0f, 3.0f, adx, adz);
		glEnable(GL_TEXTURE_2D);
		glPopMatrix(1);
	}

	if (!sniperZoom) {
		if (!inCutscene && !player::g.inVehicle && !player::isParachuting() && !player::isSwimming())
			weaponmodel::drawShadow(0.0f, player::g.z - vz, 0.0f, 0.48f, 0.48f, player::g.heading);
		if (player::isParachuting()) weaponmodel::drawParachute(0.0f, 0.0f, 0.0f, player::g.heading);
	}
	if (world::area() == 0) sky::drawWeatherFx(view);
	if (sniperZoom) {
		// Sniper scope crosshair + vignette overlay (v16 coords 0..256 x 0..192)
		glMatrixMode(GL_PROJECTION);
		glLoadIdentity();
		glOrthof32(0, 256, 192, 0, -4096, 4096);
		glMatrixMode(GL_MODELVIEW);
		glLoadIdentity();
		glDisable(GL_TEXTURE_2D);
		glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(63));
		glColor(RGB15(0, 0, 0));
		glBegin(GL_QUADS);
		// Outer scope bars (top, bottom, left, right)
		glVertex3v16(0, 0, 0); glVertex3v16(256, 0, 0); glVertex3v16(256, 18, 0); glVertex3v16(0, 18, 0);
		glVertex3v16(0, 174, 0); glVertex3v16(256, 174, 0); glVertex3v16(256, 192, 0); glVertex3v16(0, 192, 0);
		glVertex3v16(0, 18, 0); glVertex3v16(28, 18, 0); glVertex3v16(28, 174, 0); glVertex3v16(0, 174, 0);
		glVertex3v16(228, 18, 0); glVertex3v16(256, 18, 0); glVertex3v16(256, 174, 0); glVertex3v16(228, 174, 0);
		// Crisp green crosshair hairlines + center tick
		glColor(RGB15(4, 31, 4));
		glVertex3v16(28, 95, 0); glVertex3v16(228, 95, 0); glVertex3v16(228, 97, 0); glVertex3v16(28, 97, 0);
		glVertex3v16(127, 18, 0); glVertex3v16(129, 18, 0); glVertex3v16(129, 174, 0); glVertex3v16(127, 174, 0);
		glEnd();
		glEnable(GL_TEXTURE_2D);
	}
	if (customProj || sniperZoom) {
		glMatrixMode(GL_PROJECTION);
		glLoadIdentity();
		gluPerspective(video::FOV_Y, 256.0f / 192.0f, video::NEAR_PLANE, video::FAR_PLANE);
		glMatrixMode(GL_MODELVIEW);
	}
}

int polyCount() { int n = 0; glGetInt(GL_GET_POLYGON_RAM_COUNT, &n); return n; }
int vertCount() { int n = 0; glGetInt(GL_GET_VERTEX_RAM_COUNT, &n); return n; }

}
