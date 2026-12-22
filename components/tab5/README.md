# tab5 — one-call bring-up

```c
#include "tab5.h"
ESP_ERROR_CHECK(tab5_init(NULL));   // display, touch, keyboard, IMU, clock
```

Order: SDIO D3 release → I2C + expanders + safe pin state → panel reset → display → touch →
IMU → keyboard task → clock from the RTC. `tab5_config_t` turns parts off.
Not started here: Wi-Fi (`net_service_start()`), audio (`audio_init()`), camera (`camera_init()`).

Runs once: a second `tab5_init()` touches no driver (re-applying the safe pin state would cut
the C6, speaker and camera rails) and returns the first call's result, an error included.
Retry or add a part later through its own init (`display_init()`, `touch_init()`, ...).
