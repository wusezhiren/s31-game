/* S31 裁剪非核心功能（金手指、补丁、GBP、缓存调试、FD VFS）最小安全桩实现 */
#include <mgba/core/cache-set.h>
#include <mgba/core/cheats.h>
#include <mgba/gba/interface.h>
#include <mgba/internal/gba/cheats.h>
#include <mgba/internal/gba/renderers/cache-set.h>
#include <mgba/internal/gba/sio/gbp.h>
#include <mgba-util/patch.h>
#include <mgba-util/vfs.h>

DEFINE_VECTOR(mCheatSets, struct mCheatSet*);

struct mCheatDevice* GBACheatDeviceCreate(void) {
	return NULL;
}

void mCheatDeviceDestroy(struct mCheatDevice* device) {
	(void) device;
}

void mCheatRefresh(struct mCheatDevice* device, struct mCheatSet* set) {
	(void) device;
	(void) set;
}

bool loadPatch(struct VFile* vf, struct Patch* patch) {
	(void) vf;
	(void) patch;
	return false;
}

void GBASIOPlayerInit(struct GBASIOPlayer* gbp) {
	if (gbp) {
		memset(gbp, 0, sizeof(*gbp));
	}
}

void GBASIOPlayerReset(struct GBASIOPlayer* gbp) {
	(void) gbp;
}

void GBASIOPlayerUpdate(struct GBA* gba) {
	(void) gba;
}

void GBAVideoCacheWriteVideoRegister(struct mCacheSet* cache, uint32_t address, uint16_t value) {
	(void) cache;
	(void) address;
	(void) value;
}

void mCacheSetWriteVRAM(struct mCacheSet* cache, uint32_t address) {
	(void) cache;
	(void) address;
}

void mCacheSetWritePalette(struct mCacheSet* cache, uint32_t entry, color_t color) {
	(void) cache;
	(void) entry;
	(void) color;
}

struct VFile* VFileOpenFD(const char* path, int flags) {
	(void) path;
	(void) flags;
	return NULL;
}
