#include "game/weaponmodel.h"

#include <math.h>
#include <nds.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "assets/ds_formats.h"
#include "assets/model.h"
#include "assets/texture.h"
#include "audio/aeaudio.h"
#include "audio/aesoundmanager.h"
#include "game/collision.h"
#include "game/peds.h"
#include "game/player.h"
#include "game/streaming.h"
#include "game/vehicle.h"
#include "game/world.h"
#include "mem/mem.h"
#include "render/gxlist.h"
#include "render/sky.h"

namespace weaponmodel {

static constexpr int MAX_TEX = 4;
static constexpr int MAX_TRACERS = 12;
static constexpr int MAX_PROJ = 8;
static constexpr int MAX_BLASTS = 4;
static constexpr int MAX_FIRES = 6;
static constexpr int MAX_PUFFS = 12;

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
	bool hit, muzzle;
};
struct Projectile {
	bool active;
	ProjKind kind;
	float pos[3], vel[3];
	uint16_t fuse; // ticks remaining (60 Hz)
};
struct Blast {
	float pos[3], radius;
	uint8_t life, maxLife;
};
struct FirePool {
	float pos[3];
	uint16_t life;
};
struct Puff {
	float pos[3], vel[3];
	uint8_t life;
	uint8_t kind; // 0 = spray, 1 = flame, 2 = blood, 3 = water splash
};
struct LockInfo {
	bool active;
	float pos[3], hpRatio;
};

static Tracer s_tracers[MAX_TRACERS];
static Projectile s_proj[MAX_PROJ];
static Blast s_blasts[MAX_BLASTS];
static FirePool s_fires[MAX_FIRES];
static Puff s_puffs[MAX_PUFFS];
static LockInfo s_lock;
static u32* s_npcGunList;
static bool s_npcGunTried;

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

void init() { shutdown(); }

void shutdown() {
	freeCurrent();
	mem::free(s_npcGunList);
	s_npcGunList = nullptr;
	s_npcGunTried = false;
	s_wantType = player::WEAPON_UNARMED;
	memset(s_tracers, 0, sizeof s_tracers);
	memset(s_proj, 0, sizeof s_proj);
	memset(s_blasts, 0, sizeof s_blasts);
	memset(s_fires, 0, sizeof s_fires);
	memset(s_puffs, 0, sizeof s_puffs);
	s_lock = {};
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

void drawNpcGun() {
	if (!s_npcGunList && !s_npcGunTried && streaming::g_models.isOpen()) {
		s_npcGunTried = true;
		ds::PackEntry de;
		if (streaming::g_models.find("colt45.dff", de)) {
			mem::Scratch scratch;
			void* blob = scratch.alloc(de.size);
			if (blob && streaming::g_models.read(de.offset, blob, de.size)) {
				if (mdl::Model* m = mdl::load(blob)) {
					const u32 cap = 1024;
					u32* buf = (u32*)scratch.alloc(cap * 4);
					if (buf) {
						gx::ListBuilder dl(buf, cap);
						for (int g = 0; g < m->numGeoms; g++) {
							const mdl::Geometry& geo = m->geoms[g];
							const int nv = geo.h->numVerts;
							for (int mi = 0; mi < geo.h->numMaterials; mi++) {
								const ds::GeometryMaterial& mat = geo.mats[mi];
								if (strstr(mat.texture, "muzzle")) continue;
								dl.cmd(gx::CMD_POLYGON_ATTR, POLY_ALPHA(31) | POLY_CULL_NONE | POLY_FOG);
								dl.cmd(gx::CMD_COLOR, RGB15(7, 7, 8));
								dl.cmd(gx::CMD_BEGIN_VTXS, GL_TRIANGLES);
								for (uint32_t i = mat.firstIndex; i < mat.firstIndex + mat.numIndices; i++) {
									const int v = geo.idx[i] < nv ? geo.idx[i] : 0;
									const s32 x = posAt(geo, v, 0), y = posAt(geo, v, 1), z = posAt(geo, v, 2);
									dl.cmd(gx::CMD_VTX_16, (u32)(u16)(s16)x | ((u32)(u16)(s16)y << 16), (u32)(u16)(s16)z);
								}
							}
						}
						const u32 n = dl.finish();
						if (n) {
							s_npcGunList = (u32*)mem::alloc(n * 4, mem::TAG_MODEL);
							if (s_npcGunList) {
								memcpy(s_npcGunList, buf, n * 4);
								gx::flushList(s_npcGunList);
							}
						}
					}
					mdl::free(m);
				}
			}
		}
	}
	if (!s_npcGunList) return;
	glBindTexture(GL_TEXTURE_2D, 0);
	gx::callList(s_npcGunList);
}

void drawShadow(float x, float y, float z, float halfW, float halfL, float headingRad) {
	const tex::Texture* t = sky::glowTexture();
	if (!t) return;
	const float sn = sinf(headingRad), cs = cosf(headingRad);
	// Right = (cs, 0, -sn), Fwd = (-sn, 0, -cs) in GL coords
	const float rx = cs * halfW, rz = -sn * halfW;
	const float fx = -sn * halfL, fz = -cs * halfL;
	glPushMatrix();
	glTranslatef(x, y + 0.04f, z);
	glScalef(4.0f, 4.0f, 4.0f);
	glPolyFmt(POLY_ALPHA(11) | POLY_CULL_NONE | POLY_ID(52) | POLY_FOG);
	glBindTexture(GL_TEXTURE_2D, t->id);
	glColor(RGB15(0, 0, 0));
	const t16 tw = inttot16(t->w), th = inttot16(t->h);
	static const s8 k[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
	glBegin(GL_QUADS);
	for (int i = 0; i < 4; i++) {
		const float vx = (rx * k[i][0] + fx * k[i][1]) * 0.25f;
		const float vz = (rz * k[i][0] + fz * k[i][1]) * 0.25f;
		glTexCoord2t16(k[i][0] > 0 ? tw : 0, k[i][1] > 0 ? 0 : th);
		glVertex3v16(floattov16(vx), 0, floattov16(vz));
	}
	glEnd();
	glBindTexture(GL_TEXTURE_2D, 0);
	glPopMatrix(1);
}

void addBlood(float x, float y, float z) {
	int slot = 0;
	for (int i = 0; i < MAX_PUFFS; i++) {
		if (!s_puffs[i].life) { slot = i; break; }
		if (s_puffs[i].life < s_puffs[slot].life) slot = i;
	}
	s_puffs[slot] = { { x, y, z }, { 0.0f, 0.0f, 1.0f }, 14, 2 };
}

void addSplash(float x, float y, float z) {
	int slot = 0;
	for (int i = 0; i < MAX_PUFFS; i++) {
		if (!s_puffs[i].life) { slot = i; break; }
		if (s_puffs[i].life < s_puffs[slot].life) slot = i;
	}
	s_puffs[slot] = { { x, y, z }, { 0.0f, 0.0f, 2.2f }, 16, 3 };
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
	tr.hit = hit;
	tr.muzzle = muzzleFlash;
}

static void spawnFire(float x, float y, float z) {
	int slot = 0;
	for (int i = 0; i < MAX_FIRES; i++) {
		if (!s_fires[i].life) { slot = i; break; }
		if (s_fires[i].life < s_fires[slot].life) slot = i;
	}
	s_fires[slot] = { { x, y, z }, 240 };
}

void spawnExplosion(float x, float y, float z, float radius, float damage) {
	int slot = 0;
	for (int i = 0; i < MAX_BLASTS; i++) {
		if (!s_blasts[i].life) { slot = i; break; }
		if (s_blasts[i].life < s_blasts[slot].life) slot = i;
	}
	s_blasts[slot] = { { x, y, z }, radius, 22, 22 };
	// Audio (GENRL BANK_EXPLOSIONS main blast)
	aesound::Params sp;
	sp.bank = ae::BANK_GENRL_EXPLOSIONS;
	sp.id = ae::SND_EXPLOSIONS_NEAR_L;
	sp.x = x; sp.y = y; sp.z = z;
	sp.volume = 0.0f;
	sp.rollOff = 4.0f;
	aesound::play(sp);
	// Physical blast damage on peds, vehicles & player
	peds::explosion(x, y, z, radius, damage);
	veh::explosion(x, y, z, radius, damage);
	const float dx = player::g.x - x, dy = player::g.y - y, dz = player::g.z - z;
	const float d = sqrtf(dx * dx + dy * dy + dz * dz);
	if (d < radius && player::g.health > 0.0f) {
		player::takeDamage(damage * 0.55f * (1.0f - d / radius));
	}
	player::registerCrime(player::CRIME_DAMAGED_PED);
}

void spawnProjectile(ProjKind kind, const float pos[3], const float vel[3]) {
	int slot = 0;
	for (int i = 0; i < MAX_PROJ; i++) {
		if (!s_proj[i].active) { slot = i; break; }
		if (s_proj[i].fuse < s_proj[slot].fuse) slot = i;
	}
	Projectile& p = s_proj[slot];
	p.active = true;
	p.kind = kind;
	memcpy(p.pos, pos, 12);
	memcpy(p.vel, vel, 12);
	p.fuse = kind == PROJ_GRENADE ? 130 : kind == PROJ_MOLOTOV ? 180 : 210;
}

void addSpray(const float pos[3], const float dir[3], bool isFlame) {
	int slot = 0;
	for (int i = 0; i < MAX_PUFFS; i++) {
		if (!s_puffs[i].life) { slot = i; break; }
		if (s_puffs[i].life < s_puffs[slot].life) slot = i;
	}
	Puff& pf = s_puffs[slot];
	memcpy(pf.pos, pos, 12);
	const float spd = isFlame ? 9.0f : 6.0f;
	pf.vel[0] = dir[0] * spd;
	pf.vel[1] = dir[1] * spd;
	pf.vel[2] = dir[2] * spd + (isFlame ? 0.8f : 0.2f);
	pf.life = isFlame ? 18 : 14;
	pf.kind = isFlame ? 1 : 0;
	// Short-range cone damage on peds
	float b[3] = { pos[0] + dir[0] * 4.2f, pos[1] + dir[1] * 4.2f, pos[2] + dir[2] * 4.2f };
	peds::bulletHit(pos, b, isFlame ? player::WEAPON_FLAMETHROWER : player::WEAPON_SPRAYCAN);
}

void setLockTarget(bool active, float x, float y, float z, float hpRatio) {
	s_lock.active = active;
	s_lock.pos[0] = x; s_lock.pos[1] = y; s_lock.pos[2] = z;
	s_lock.hpRatio = hpRatio;
}

void update() {
	static constexpr float DT = 1.0f / 60.0f;
	for (Tracer& tr : s_tracers)
		if (tr.life > 0) tr.life--;
	for (Blast& b : s_blasts)
		if (b.life > 0) b.life--;
	for (Puff& pf : s_puffs) {
		if (!pf.life) continue;
		pf.life--;
		for (int k = 0; k < 3; k++) pf.pos[k] += pf.vel[k] * DT;
		pf.vel[2] += pf.kind == 1 ? 1.8f * DT : pf.kind >= 2 ? -4.5f * DT : 0.2f * DT;
	}
	for (FirePool& f : s_fires) {
		if (!f.life) continue;
		f.life--;
		if ((f.life & 15) == 0) {
			peds::explosion(f.pos[0], f.pos[1], f.pos[2], 2.4f, 12.0f);
			const float dx = player::g.x - f.pos[0], dy = player::g.y - f.pos[1], dz = player::g.z - f.pos[2];
			if (dx * dx + dy * dy < 2.1f * 2.1f && fabsf(dz) < 1.8f) player::takeDamage(5.0f);
		}
	}
	for (Projectile& p : s_proj) {
		if (!p.active) continue;
		if (p.kind != PROJ_ROCKET) p.vel[2] -= 18.0f * DT;
		const float next[3] = {
			p.pos[0] + p.vel[0] * DT,
			p.pos[1] + p.vel[1] * DT,
			p.pos[2] + p.vel[2] * DT
		};
		col::Hit h{};
		bool hitWorld = col::available() && col::castSegment(p.pos, next, h);
		if (p.kind == PROJ_ROCKET) {
			float segB[3] = { next[0], next[1], next[2] };
			const bool hitPed = peds::bulletHit(p.pos, segB, player::WEAPON_RLAUNCHER);
			const bool hitVeh = veh::bulletHit(p.pos, segB, 120.0f);
			if (hitWorld || hitPed || hitVeh || --p.fuse == 0) {
				const float ex = hitWorld ? h.x : segB[0];
				const float ey = hitWorld ? h.y : segB[1];
				const float ez = hitWorld ? h.z : segB[2];
				p.active = false;
				spawnExplosion(ex, ey, ez, 9.5f, 160.0f);
				continue;
			}
			// Rocket exhaust trail puff
			if ((p.fuse & 1) == 0) {
				const float back[3] = { -p.vel[0] * 0.05f, -p.vel[1] * 0.05f, -p.vel[2] * 0.05f };
				addSpray(p.pos, back, true);
			}
			memcpy(p.pos, next, 12);
		} else if (p.kind == PROJ_MOLOTOV) {
			if (hitWorld || --p.fuse == 0) {
				const float ex = hitWorld ? h.x : next[0];
				const float ey = hitWorld ? h.y : next[1];
				const float ez = hitWorld ? h.z : next[2];
				p.active = false;
				spawnExplosion(ex, ey, ez, 4.5f, 45.0f);
				spawnFire(ex, ey, ez);
				continue;
			}
			memcpy(p.pos, next, 12);
		} else { // PROJ_GRENADE: bounces with restitution until fuse expires
			if (hitWorld) {
				const float vn = p.vel[0] * h.nx + p.vel[1] * h.ny + p.vel[2] * h.nz;
				if (vn < 0.0f) {
					p.vel[0] = (p.vel[0] - 1.45f * vn * h.nx) * 0.72f;
					p.vel[1] = (p.vel[1] - 1.45f * vn * h.ny) * 0.72f;
					p.vel[2] = (p.vel[2] - 1.45f * vn * h.nz) * 0.72f;
				}
				p.pos[0] = h.x + h.nx * 0.08f;
				p.pos[1] = h.y + h.ny * 0.08f;
				p.pos[2] = h.z + h.nz * 0.08f;
			} else {
				memcpy(p.pos, next, 12);
			}
			if (--p.fuse == 0) {
				p.active = false;
				spawnExplosion(p.pos[0], p.pos[1], p.pos[2], 8.5f, 140.0f);
			}
		}
	}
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

void drawParachute(float x, float y, float z, float heading) {
	glPushMatrix();
	glTranslatef(x, y + 2.15f, z);
	glRotatef(heading * (180.0f / 3.14159265f), 0.0f, 1.0f, 0.0f);
	glDisable(GL_TEXTURE_2D);
	glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(51));
	// Canopy arch (5 panels)
	static const float px[6] = { -1.8f, -1.1f, -0.35f, 0.35f, 1.1f, 1.8f };
	static const float py[6] = { -0.3f,  0.2f,  0.45f, 0.45f, 0.2f, -0.3f };
	glBegin(GL_QUADS);
	for (int i = 0; i < 5; i++) {
		glColor((i & 1) ? RGB15(28, 28, 28) : RGB15(24, 6, 4));
		glVertex3v16(floattov16(px[i]),     floattov16(py[i]),     floattov16(-0.75f));
		glVertex3v16(floattov16(px[i + 1]), floattov16(py[i + 1]), floattov16(-0.75f));
		glVertex3v16(floattov16(px[i + 1]), floattov16(py[i + 1]), floattov16( 0.75f));
		glVertex3v16(floattov16(px[i]),     floattov16(py[i]),     floattov16( 0.75f));
	}
	glEnd();
	// Suspension lines down to CJ's harness
	glBegin(GL_TRIANGLES);
	glColor(RGB15(8, 8, 8));
	const float lx[2] = { -1.4f, 1.4f };
	for (float sx : lx) {
		glVertex3v16(floattov16(sx), floattov16(-0.1f), 0);
		glVertex3v16(floattov16(sx * 0.15f), floattov16(-1.5f), 0);
		glVertex3v16(floattov16(sx * 0.15f), floattov16(-1.5f), 0);
	}
	glEnd();
	glEnable(GL_TEXTURE_2D);
	glPopMatrix(1);
}

void drawEffects(float ox, float oy, float oz, float yaw, float pitch) {
	const float sy = sinf(yaw), cy = cosf(yaw), sp = sinf(pitch), cp = cosf(pitch);
	const float R[3] = { cy, 0.0f, -sy }, U[3] = { -sp * sy, cp, -sp * cy };
	const tex::Texture* glow = sky::glowTexture();

	// 1. Bullet tracer ribbons
	bool anyTr = false;
	for (const Tracer& tr : s_tracers) anyTr |= tr.life > 0;
	if (anyTr) {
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
			if (mx > 7.5f) { const float s = 7.5f / mx; ex *= s; ey *= s; ez *= s; }
			const float hw = 0.006f;
			const float wx = R[0] * hw, wy = U[1] * hw * 0.5f, wz = R[2] * hw;
			glColor(tr.life >= 4 ? RGB15(31, 31, 24) : RGB15(31, 24, 10));
			glVertex3v16(floattov16(ax - wx), floattov16(ay - wy), floattov16(az - wz));
			glVertex3v16(floattov16(ax + wx), floattov16(ay + wy), floattov16(az + wz));
			glColor(RGB15(31, 18, 4));
			glVertex3v16(floattov16(ex + wx), floattov16(ey + wy), floattov16(ez + wz));
			glVertex3v16(floattov16(ex - wx), floattov16(ey - wy), floattov16(ez - wz));
		}
		glEnd();
		glEnable(GL_TEXTURE_2D);
		glPopMatrix(1);
	}

	// 2. Muzzle flashes, impact sparks, projectiles, explosions, fire pools & spray puffs
	int id = 56;
	if (glow) {
		for (const Tracer& tr : s_tracers) {
			if (!tr.life) continue;
			if (tr.muzzle && tr.life >= 3)
				drawGlowSprite(tr.a[0] - ox, tr.a[2] - oz, -(tr.a[1] - oy), 0.42f, RGB15(31, 28, 12), 30, R, U, glow, id++);
			if (tr.hit && tr.life >= 2)
				drawGlowSprite(tr.b[0] - ox, tr.b[2] - oz, -(tr.b[1] - oy), 0.32f, RGB15(31, 22, 8), 24, R, U, glow, id++);
		}
		for (const Projectile& p : s_proj) {
			if (!p.active) continue;
			const u16 col = p.kind == PROJ_ROCKET ? RGB15(31, 22, 6) :
			                p.kind == PROJ_MOLOTOV ? RGB15(31, 14, 4) : RGB15(10, 26, 10);
			drawGlowSprite(p.pos[0] - ox, p.pos[2] - oz, -(p.pos[1] - oy),
			               p.kind == PROJ_ROCKET ? 0.55f : 0.28f, col, 31, R, U, glow, id++);
		}
		for (const Blast& b : s_blasts) {
			if (!b.life) continue;
			const float progress = 1.0f - (float)b.life / (float)b.maxLife;
			const float sz = 1.2f + progress * (b.radius * 0.7f);
			const int alpha = (int)((1.0f - progress) * 30.0f);
			const u16 col = progress < 0.35f ? RGB15(31, 31, 20) : RGB15(31, 14, 2);
			drawGlowSprite(b.pos[0] - ox, b.pos[2] - oz + 0.5f, -(b.pos[1] - oy), sz, col, alpha, R, U, glow, id++);
		}
		for (const FirePool& f : s_fires) {
			if (!f.life) continue;
			const float flicker = 0.85f + 0.25f * (float)((f.life * 7) & 3) * 0.33f;
			drawGlowSprite(f.pos[0] - ox, f.pos[2] - oz + 0.45f, -(f.pos[1] - oy),
			               1.5f * flicker, RGB15(31, 16, 2), 26, R, U, glow, id++);
		}
		for (const Puff& pf : s_puffs) {
			if (!pf.life) continue;
			const u16 col = pf.kind == 1 ? RGB15(31, 18, 4) :
			                pf.kind == 2 ? RGB15(26, 2, 2) :
			                pf.kind == 3 ? RGB15(22, 29, 31) : RGB15(20, 30, 24);
			const float sz = pf.kind == 1 ? 0.65f : pf.kind == 3 ? 0.85f : 0.45f;
			drawGlowSprite(pf.pos[0] - ox, pf.pos[2] - oz, -(pf.pos[1] - oy),
			               sz, col, pf.life + 8, R, U, glow, id++);
		}
	}

	// 3. GTA SA Lock-on 3D Target Reticle Diamond (green -> yellow -> red by health)
	if (s_lock.active) {
		const float lx = s_lock.pos[0] - ox, ly = s_lock.pos[2] - oz, lz = -(s_lock.pos[1] - oy);
		const u16 col = s_lock.hpRatio > 0.6f ? RGB15(6, 31, 6) :
		                s_lock.hpRatio > 0.3f ? RGB15(31, 26, 4) : RGB15(31, 4, 4);
		glPushMatrix();
		glTranslatef(lx, ly, lz);
		glDisable(GL_TEXTURE_2D);
		glPolyFmt(POLY_ALPHA(28) | POLY_CULL_NONE | POLY_ID(62));
		glColor(col);
		const float s = 0.36f;
		const float top[3] = { U[0] * s, U[1] * s, U[2] * s };
		const float rgt[3] = { R[0] * s, R[1] * s, R[2] * s };
		glBegin(GL_TRIANGLES);
		// 4 diamond edges as thin line tris
		auto edge = [&](const float a[3], const float b[3]) {
			glVertex3v16(floattov16(a[0]), floattov16(a[1]), floattov16(a[2]));
			glVertex3v16(floattov16(b[0]), floattov16(b[1]), floattov16(b[2]));
			glVertex3v16(floattov16(b[0]), floattov16(b[1]), floattov16(b[2]));
		};
		const float bot[3] = { -top[0], -top[1], -top[2] };
		const float lft[3] = { -rgt[0], -rgt[1], -rgt[2] };
		edge(top, rgt); edge(rgt, bot); edge(bot, lft); edge(lft, top);
		glEnd();
		glEnable(GL_TEXTURE_2D);
		glPopMatrix(1);
	}

	glBindTexture(GL_TEXTURE_2D, 0);
	glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK);
}

int loadedWeapon() { return s_list ? s_curType : player::WEAPON_UNARMED; }
int activeTracers() { int n = 0; for (const Tracer& tr : s_tracers) n += tr.life > 0; return n; }
int activeProjectiles() { int n = 0; for (const Projectile& p : s_proj) n += p.active; return n; }
int activeExplosions() { int n = 0; for (const Blast& b : s_blasts) n += b.life > 0; return n; }

} // namespace weaponmodel
