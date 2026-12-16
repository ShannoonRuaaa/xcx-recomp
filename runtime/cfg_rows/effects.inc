// Graphics tab, Effects: ambient occlusion, bloom, depth of field.
// Rows: runtime/cfg_rows/README.md.
CFG_ROW("AO", "graphics", "original", "original|light|medium|strong|ray", LIVE)   // vk_ao.c: ambient occlusion
CFG_CREDIT("AO", NULL, "TechnoOerba", NULL)
CFG_CREDIT("AO", "ray", "ShannoonRuaaa", NULL)
CFG_ROW("BLOOM", "graphics", "original", "off|soft|original|strong|intense", LIVE)   // vk_exec_draw.c bloom_scale; by amount
CFG_CREDIT("BLOOM", NULL, "TechnoOerba", NULL)
CFG_ROW("BOKEH", "graphics", "off", "off|horizon|vista|portrait", LIVE)   // vk_bokeh.c: far depth of field
CFG_CREDIT("BOKEH", NULL, "TechnoOerba", NULL)
CFG_ROW("BOKEH_SKY", "graphics", "0", "0|1", LIVE)   // vk_bokeh.c: 1 = the sky blurs too (default: it stays sharp)
CFG_CREDIT("BOKEH_SKY", NULL, "TechnoOerba", NULL)
CFG_ROW("BOKEH_CLOUDS", "graphics", "0", "0|1", LIVE)   // vk_bokeh.c: 1 = the clouds blur too (default: they stay sharp)
CFG_CREDIT("BOKEH_CLOUDS", NULL, "TechnoOerba", NULL)
