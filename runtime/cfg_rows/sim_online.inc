// Game tab, group Online: simulated online (sim_online.c, sim_text.c). Rows: runtime/cfg_rows/README.md.
CFG_ROW("ONLINE_MODE", "game", "off", "off|simulated|coop|hybrid", LIVE)   // sim_online.c: the Online row (sim_online_apply)
CFG_CREDIT("ONLINE_MODE", NULL, "TechnoOerba", NULL)
CFG_CREDIT("ONLINE_MODE", "simulated", "TechnoOerba", NULL)
CFG_CREDIT("ONLINE_MODE", "coop", "m90403|WarpedEdge|TechnoOerba", NULL)   // a co-op add-on's own credit wins (online_route.c)
CFG_CREDIT_PARTS("ONLINE_MODE", "hybrid", "coop|simulated")
CFG_ROW("SIM_ONLINE", NULL, "1", "0|1", RESTART)   // the patch set's key; online_mode decides (online_owners_init)
CFG_CREDIT("SIM_ONLINE", NULL, "TechnoOerba", NULL)
CFG_ROW("ONLINE_PROMPT", NULL, "1", "0|1", RESTART)   // the load's online prompt's patch set (sim_prompt_answer)
CFG_CREDIT("ONLINE_PROMPT", NULL, "TechnoOerba", NULL)
CFG_ROW("COOP_CARD", NULL, "1", "0|1", RESTART)   // the squad screen's first card in Co-op (sim_squad_card)
CFG_CREDIT("COOP_CARD", NULL, "TechnoOerba", NULL)
CFG_ROW("SIM_ACTIVITY", "game", "steady", "quiet|steady|lively", LIVE)   // sim_roster.c: how many squad mates are online
CFG_CREDIT("SIM_ACTIVITY", NULL, "TechnoOerba", NULL)
CFG_KEY("SQUAD_TASKS_PATCH")   // squad_local.c: the patch set's key, switched at the join and the leave
