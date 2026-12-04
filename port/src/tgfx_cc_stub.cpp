/* DL=0 stub: gfx_opengl references the combiner compiler's feature decode for
 * its (interpreter-only) shader path. No interpreter draws exist in a native
 * build, so the decode is an inert zero-fill. Linked only at TUROK_GBI_DL=0. */
#include <cstdint>
#include <cstring>
#include "gfx_cc.h"
void gfx_cc_get_features(uint64_t shader_id0, uint32_t shader_id1, struct CCFeatures *cc_features)
{
    (void) shader_id0; (void) shader_id1;
    if (cc_features) memset(cc_features, 0, sizeof(*cc_features));
}
