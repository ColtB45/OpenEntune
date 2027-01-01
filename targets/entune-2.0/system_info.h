#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Identity and firmware values matching the fields saved by backup.sh /
 * tools/start.sh in ident.txt.  Missing fields are filled with "UNKNOWN" or
 * "NOT FOUND" so callers can render them directly. */
struct oe_system_info {
  char dist[32];
  char part[32];
  char model[32];
  char platform[32];
  char vehicle[32];
  char serial[32];
  char main_fw[64];
  char identity[128];
  char j5_fw[64];
  char nav_fw[64];
  char os_sys[32];
  char os_release[32];
  char os_version[64];
};

/* Read the per-unit SPID, version files, USRCONF and uname().  Always fills
 * every field; returns 0. */
int oe_read_system_info(struct oe_system_info *out);

#ifdef __cplusplus
}
#endif
