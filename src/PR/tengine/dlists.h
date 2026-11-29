// dlists.h

extern Vp	vp;

// static display lists
extern Gfx 	rspinit_dl[];
extern Gfx 	rdpinit_dl[];
extern Gfx	clearcfb_dl[];
extern Gfx	mip_map_dl[];
extern Gfx	mip_map_mirror_dl[];
extern Gfx	mip_map_detail2x2_dl[];
extern Gfx	mip_map_detail4x4_dl[];
extern Gfx	shadow_dl[];
extern Gfx	decal_shadow_dl[];

/* GBI-free S7: shadow_dl/decal_shadow_dl = <state half> + <geometry half>, so the native path
 * can emit the state and replace only the vertex/triangle leaf with a marker. */
extern Gfx	shadow_state_dl[];
extern Gfx	decal_shadow_state_dl[];
extern Gfx	shadow_geom_dl[];

extern Lights1	thelight;
