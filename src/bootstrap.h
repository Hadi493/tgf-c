#ifndef TGF_BOOTSTRAP_H_
#define TGF_BOOTSTRAP_H_

/* First-run config creation (05 §2.3).
 * Returns 1 when a config was written and startup may continue, 0 when the
 * caller must exit 1 (placeholder template written, or nothing could be
 * written). */
int bootstrap_config(const char *cfg_path);

#endif
