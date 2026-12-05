#include "game/weaponmodel.h"

#include <math.h>
#include <nds.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "assets/ds_formats.h"
#include "assets/model.h"
#include "assets/texture.h"
#include "game/player.h"
#include "game/streaming.h"
#include "game/world.h"
#include "mem/mem.h"
#include "render/gxlist.h"
#include "render/sky.h"

namespace weaponmodel {

static constexpr int MAX_TEX = 4;
static constexpr int MAX_TRACERS = 12;

struct Entry { int type; const char* name; };
static const Entry k_models[] = {
	{ player::WEAPON_BRASSKNUCKLE,    "brassknuckle" },
	{ player::WEAPON_GOLFCLUB,        "golfclub" },
	{ player::WEAPON_NIGHTSTICK,      "nitestick" },
	{ player::WEAPON_KNIFE,           "knifecur" },
	{ player::WEAPON_BASEBALLBAT,     "bat" },
	{ player::WEAPON_SHOVEL,          "shovel" },
	{ player::WEAPON_POOLCUE,         "poolcue" },
	{ player::WEAPON_KATANA,          "katana" },
	{ player::WEAPON_CHAINSAW,        "chnsaw" },
	{ player::WEAPON_DILDO1,          "gun_dildo1" },
	{ player::WEAPON_DILDO2,          "gun_dildo2" },
	{ player::WEAPON_VIBE1,           "gun_vibe1" },
	{ player::WEAPON_VIBE2,           "gun_vibe2" },
	{ player::WEAPON_FLOWERS,         "flowera" },
	{ player::WEAPON_CANE,            "gun_cane" },
	{ player::WEAPON_GRENADE,         "grenade" },
	{ player::WEAPON_TEARGAS,         "teargas" },
	{ player::WEAPON_MOLOTOV,         "molotov" },
	{ player::WEAPON_PISTOL,          "colt45" },
	{ player::WEAPON_PISTOL_SILENCED, "silenced" },
	{ player::WEAPON_DESERT_EAGLE,    "desert_eagle" },
	{ player::WEAPON_SHOTGUN,         "chromegun" },
	{ player::WEAPON_SAWNOFF,         "sawnoff" },
	{ player::WEAPON_SPAS12,          "shotgspa" },
	{ player::WEAPON_MICRO_UZI,       "micro_uzi" },
	{ player::WEAPON_MP5,             "mp5lng" },
	{ player::WEAPON_AK47,            "ak47" },
	{ player::WEAPON_M4,              "m4" },
	{ player::WEAPON_TEC9,            "tec9" },
	{ player::WEAPON_COUNTRYRIFLE,    "cuntgun" },
	{ player::WEAPON_SNIPERRIFLE,     "sniper" },
	{ player::WEAPON_RLAUNCHER,       "rocketla" },
	{ player::WEAPON_RLAUNCHER_HS,    "rocketla" },
	{ player::WEAPON_FLAMETHROWER,    "flame" },
	{ player::WEAPON_MINIGUN,         "minigun" },
	{ player::WEAPON_SATCHEL,         "satchel" },
	{ player::WEAPON_DETONATOR,       "bomb" },
	{ player::WEAPON_SPRAYCAN,        "spraycan" },
	{ player::WEAPON_EXTINGUISHER,    "fire_ex" },
	{ player::WEAPON_CAMERA,          "camera" },
	{ player::WEAPON_PARACHUTE,       "gun_para" },
};

static int s_curType = player::WEAPON_UNARMED;
static int s_wantType = player::WEAPON_UNARMED;
static u32* s_list;
static int s_scaleExp;
static tex::Texture* s_tex[MAX_TEX];
static char s_texName[MAX_TEX][32];
static int s_numTex;
static u16 s_light = 0x7FFF;

struct Tracer {
	float a[3], b[3];
	uint8_t life;
	uint8_t maxLife;
	bool hit;
	bool muzzle;
};
static Tracer s_tracers[MAX_TRACERS];

static const char* modelNameFor(int type) {
	for (const Entry& e : k_models)
		if (e.type == type) return e.name;
	return nullptr;
}

static inline u16 tint(u16 c, u16 t) {
	auto ch = [&](int sh) { return (u16)(((((c >> sh) & 31) * (((t >> sh) & 31) + 1)) >> 5) << sh); };
	return ch(0) | ch(5) | ch(10);
}

static inline s32 posAt(const mdl::Geometry& g, int v, int k) {
	const int pe = g.h->posExp;
	return g.h->offset[k] + (pe >= 0 ? (s32)g.pos[v][k] * (1 << pe) : (s32)g.pos[v][k] >> -pe);
}

static void freeCurrent() {
	mem::free(s_list);
	s_list = nullptr;
	s_scaleExp = 0;
	for (int i = 0; i < s_numTex; i++) {
		tex::unload(s_tex[i]);
		s_tex[i] = nullptr;
	}
	s_numTex = 0;
	s_curType = player::WEAPON_UNARMED;
}

static void loadNow(int type) {
	freeCurrent();
	s_curType = type;
	const char* base = modelNameFor(type);
	if (!base || !streaming::g_models.isOpen()) return;

	char dffName[40], txdName[40];
	snprintf(dffName, sizeof dffName, "%s.dff", base);
	snprintf(txdName, sizeof txdName, "%s.txd", base);

	ds::PackEntry de;
	if (!streaming::g_models.find(dffName, de)) return;

	mem::Scratch scratch;
	void* dffBlob = scratch.alloc(de.size);
	if (!dffBlob || !streaming::g_models.read(de.offset, dffBlob, de.size)) return;
	mdl::Model* m = mdl::load(dffBlob);
	if (!m) return;

	// Load weapon TXD textures (skip HUD icons and muzzle sprites)
	ds::PackEntry pe;
	if (streaming::g_models.find(txdName, pe)) {
		void* txdBlob = scratch.alloc(pe.size);
		if (txdBlob && streaming::g_models.read(pe.offset, txdBlob, pe.size)) {
			const ds::TxdHeader* th = (const ds::TxdHeader*)txdBlob;
			if (th->magic == DS_FOURCC('D', 'T', 'X', 'D')) {
				const ds::TxdEntry* te = (const ds::TxdEntry*)((const uint8_t*)txdBlob + sizeof(ds::TxdHeader));
				for (int i = 0; i < th->count && s_numTex < MAX_TEX; i++) {
					if (strstr(te[i].name, "icon") || strstr(te[i].name, "Icon") ||
					    strstr(te[i].name, "crosshair") || strstr(te[i].name, "muzzle"))
						continue;
					tex::Texture* t = tex::load((const uint8_t*)txdBlob + te[i].offset, tex::GROUP_GAME);
					if (t) {
						s_tex[s_numTex] = t;
						snprintf(s_texName[s_numTex], sizeof s_texName[0], "%.31s", te[i].name);
						s_numTex++;
					}
				}
			}
		}
	}

	s32 maxAbs = 1;
	uint32_t numIdx = 0, numMats = 0;
	for (int g = 0; g < m->numGeoms; g++) {
		const mdl::Geometry& geo = m->geoms[g];
		numIdx += geo.h->numIndices;
		numMats += geo.h->numMaterials;
		for (int v = 0; v < geo.h->numVerts; v++)
			for (int k = 0; k < 3; k++) {
				const s32 a = posAt(geo, v, k);
				const s32 ab = a < 0 ? -a : a;
				if (ab > maxAbs) maxAbs = ab;
			}
	}
	int e = 0;
	while ((maxAbs >> e) > 32767) e++;
	s_scaleExp = e;

	const u32 cap = numIdx * 6 + numMats * 8 + 16;
	u32* buf = (u32*)scratch.alloc(cap * 4);
	if (!buf) { mdl::free(m); return; }
	gx::ListBuilder dl(buf, cap);

	for (int g = 0; g < m->numGeoms; g++) {
		const mdl::Geometry& geo = m->geoms[g];
		const int nv = geo.h->numVerts, ue = geo.h->uvExp;
		for (int mi = 0; mi < geo.h->numMaterials; mi++) {
			const ds::GeometryMaterial& mat = geo.mats[mi];
			if (strstr(mat.texture, "muzzle")) continue;
			const tex::Texture* texPtr = s_numTex > 0 ? s_tex[0] : nullptr;
			const int alpha = mat.alpha >= 248 ? 31 : (mat.alpha >> 3) | 1;
			dl.cmd(gx::CMD_POLYGON_ATTR, POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_FOG);
			dl.cmd(gx::CMD_COLOR, tint(mat.color, s_light));
			dl.cmd(gx::CMD_BEGIN_VTXS, GL_TRIANGLES);
			const bool uv = texPtr && geo.uv;
			const int tw = texPtr ? texPtr->w : 0, th = texPtr ? texPtr->h : 0;
			const uint32_t end = mat.firstIndex + mat.numIndices;
			for (uint32_t i = mat.firstIndex; i < end; i++) {
				const int v = geo.idx[i] < nv ? geo.idx[i] : 0;
				if (uv) {
					s32 u = ((s32)geo.uv[v][0] * (tw << ue)) >> 8;
					s32 tv = ((s32)geo.uv[v][1] * (th << ue)) >> 8;
					if (u < -32768) u = -32768; else if (u > 32767) u = 32767;
					if (tv < -32768) tv = -32768; else if (tv > 32767) tv = 32767;
					dl.cmd(gx::CMD_TEXCOORD, (u32)(u16)(s16)u | ((u32)(u16)(s16)tv << 16));
				}
				const s32 x = posAt(geo, v, 0) >> e;
				const s32 y = posAt(geo, v, 1) >> e;
				const s32 z = posAt(geo, v, 2) >> e;
				dl.cmd(gx::CMD_VTX_16, (u32)(u16)(s16)x | ((u32)(u16)(s16)y << 16), (u32)(u16)(s16)z);
			}
		}
	}
	const u32 n = dl.finish();
	if (n) {
		s_list = (u32*)mem::alloc(n * 4, mem::TAG_MODEL);
		if (!s_list && world::releaseRam(n * 4 + 4096)) s_list = (u32*)mem::alloc(n * 4, mem::TAG_MODEL);
		if (s_list) {
			memcpy(s_list, buf, n * 4);
			gx::flushList(s_list);
		}
	}
	mdl::free(m);
}

void init() {
	shutdown();
}

void shutdown() {
	freeCurrent();
	s_wantType = player::WEAPON_UNARMED;
	memset(s_tracers, 0, sizeof s_tracers);
}

void setWeapon(int weaponType) {
	s_wantType = weaponType;
	if (s_wantType == player::WEAPON_UNARMED) freeCurrent();
}

void setLight(uint8_t r, uint8_t g, uint8_t b) {
	s_light = RGB15(r >> 3, g >> 3, b >> 3);
}

void drawInHand() {
	if (s_wantType != s_curType) loadNow(s_wantType);
	if (!s_list) return;
	if (s_scaleExp) {
		const s32 sc = 4096 << s_scaleExp;
		MATRIX_SCALE = sc; MATRIX_SCALE = sc; MATRIX_SCALE = sc;
	}
	glBindTexture(GL_TEXTURE_2D, s_numTex > 0 && s_tex[0] ? s_tex[0]->id : 0);
	gx::callList(s_list);
	glBindTexture(GL_TEXTURE_2D, 0);
}

void addTracer(const float a[3], const float b[3], bool hit, bool muzzleFlash) {
	int slot = 0;
	for (int i = 0; i < MAX_TRACERS; i++) {
		if (!s_tracers[i].life) { slot = i; break; }
		if (s_tracers[i].life < s_tracers[slot].life) slot = i;
	}
	Tracer& tr = s_tracers[slot];
	memcpy(tr.a, a, 12);
	memcpy(tr.b, b, 12);
	tr.life = 5;
	tr.maxLife = 5;
	tr.hit = hit;
	tr.muzzle = muzzleFlash;
}

void update() {
	for (Tracer& tr : s_tracers)
		if (tr.life > 0) tr.life--;
}

static void drawGlowSprite(float x, float y, float z, float size, u16 col, int alpha,
                           const float R[3], const float U[3], const tex::Texture* t, int id) {
	if (!t || alpha <= 0) return;
	glPushMatrix();
	glTranslatef(x, y, z);
	glScalef(size, size, size);
	glPolyFmt(POLY_ALPHA(alpha > 31 ? 31 : alpha) | POLY_CULL_NONE | POLY_ID(id & 63));
	glBindTexture(GL_TEXTURE_2D, t->id);
	glColor(col);
	const t16 tw = inttot16(t->w), th = inttot16(t->h);
	static const s8 k[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
	glBegin(GL_QUADS);
	for (int i = 0; i < 4; i++) {
		glTexCoord2t16(k[i][0] > 0 ? tw : 0, k[i][1] > 0 ? 0 : th);
		glVertex3v16(floattov16(R[0] * k[i][0] + U[0] * k[i][1]),
		             floattov16(R[1] * k[i][0] + U[1] * k[i][1]),
		             floattov16(R[2] * k[i][0] + U[2] * k[i][1]));
	}
	glEnd();
	glPopMatrix(1);
}

void drawEffects(float ox, float oy, float oz, float yaw, float pitch) {
	bool any = false;
	for (const Tracer& tr : s_tracers) any |= tr.life > 0;
	if (!any) return;

	const float sy = sinf(yaw), cy = cosf(yaw), sp = sinf(pitch), cp = cosf(pitch);
	const float R[3] = { cy, 0.0f, -sy }, U[3] = { -sp * sy, cp, -sp * cy };

	// 1. Visible 3D bullet tracer ribbons (billboarded perpendicular to view so they show from behind CJ too)
	glPushMatrix();
	glScalef(8.0f, 8.0f, 8.0f);
	glDisable(GL_TEXTURE_2D);
	glPolyFmt(POLY_ALPHA(28) | POLY_CULL_NONE | POLY_ID(55));
	glBegin(GL_QUADS);
	for (const Tracer& tr : s_tracers) {
		if (!tr.life) continue;
		const float ax = (tr.a[0] - ox) * 0.125f, ay = (tr.a[2] - oz) * 0.125f, az = -(tr.a[1] - oy) * 0.125f;
		float ex = (tr.b[0] - ox) * 0.125f, ey = (tr.b[2] - oz) * 0.125f, ez = -(tr.b[1] - oy) * 0.125f;
		if (fabsf(ax) > 7.5f || fabsf(ay) > 7.5f || fabsf(az) > 7.5f) continue;
		const float mx = fmaxf(fabsf(ex), fmaxf(fabsf(ey), fabsf(ez)));
		if (mx > 7.5f) {
			const float s = 7.5f / mx;
			ex *= s; ey *= s; ez *= s;
		}
		// Ribbon half-width (~0.04m world = 0.005 in /8 space) along camera right + up
		const float hw = 0.006f;
		const float wx = R[0] * hw, wy = U[1] * hw * 0.5f, wz = R[2] * hw;
		const u16 colHead = tr.life >= 4 ? RGB15(31, 31, 24) : RGB15(31, 24, 10);
		const u16 colTail = RGB15(31, 18, 4);
		glColor(colHead);
		glVertex3v16(floattov16(ax - wx), floattov16(ay - wy), floattov16(az - wz));
		glVertex3v16(floattov16(ax + wx), floattov16(ay + wy), floattov16(az + wz));
		glColor(colTail);
		glVertex3v16(floattov16(ex + wx), floattov16(ey + wy), floattov16(ez + wz));
		glVertex3v16(floattov16(ex - wx), floattov16(ey - wy), floattov16(ez - wz));
	}
	glEnd();
	glEnable(GL_TEXTURE_2D);
	glPopMatrix(1);

	// 2. Muzzle flashes & impact sparks
	const tex::Texture* glow = sky::glowTexture();
	if (glow) {
		int id = 56;
		for (const Tracer& tr : s_tracers) {
			if (!tr.life) continue;
			if (tr.muzzle && tr.life >= 3) {
				drawGlowSprite(tr.a[0] - ox, tr.a[2] - oz, -(tr.a[1] - oy),
				               0.42f, RGB15(31, 28, 12), 30, R, U, glow, id++);
			}
			if (tr.hit && tr.life >= 2) {
				drawGlowSprite(tr.b[0] - ox, tr.b[2] - oz, -(tr.b[1] - oy),
				               0.32f, RGB15(31, 22, 8), 24, R, U, glow, id++);
			}
		}
	}
	glBindTexture(GL_TEXTURE_2D, 0);
	glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK);
}

int loadedWeapon() { return s_list ? s_curType : player::WEAPON_UNARMED; }

int activeTracers() {
	int n = 0;
	for (const Tracer& tr : s_tracers) n += tr.life > 0;
	return n;
}

} // namespace weaponmodel
