# POST registry (items, facts, checks, actions), deadline runner, deferred worker,
# and the interaction interface the UI registers (post_ui.h). No hardware access.
idf_component_register(SRCS "post_report.c" "post_runner.c" "post_ui.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_timer)
