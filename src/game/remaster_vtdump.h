#ifndef ARCANUM_GAME_REMASTER_VTDUMP_H_
#define ARCANUM_GAME_REMASTER_VTDUMP_H_

#include <stdbool.h>

// REMASTER: Developer tools for the Vormantown integration mod, see
// remaster_vtdump.c.
bool remaster_vtdump(const char* map_dir);
bool remaster_vtconvert(const char* src_dir, const char* dst_dir);
void remaster_dev_after_autoload(void);
void remaster_dev_before_main_loop(void);

#endif /* ARCANUM_GAME_REMASTER_VTDUMP_H_ */
