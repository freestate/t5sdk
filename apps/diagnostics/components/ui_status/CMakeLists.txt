# Diagnostics UI: renders the POST registry, implements post_ui.h. No hardware
# access except through the display and kbd SDK components.
idf_component_register(SRCS "gfx.c" "status_screen.c" "ui_dialog.c"
                       INCLUDE_DIRS "include"
                       REQUIRES post
                       PRIV_REQUIRES kbd display nvs_flash esp_hw_support esp_mm esp_timer esp_app_format)
