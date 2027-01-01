// The settings of libn3ds, but FatFs can format disks.
#include "../../libraries/libn3ds/source/arm9/fatfs/ffconf.h"
#undef FF_USE_MKFS
#define FF_USE_MKFS 1
