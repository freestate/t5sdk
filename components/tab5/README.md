# tab5 — one-call bring-up

```c
#include "tab5.h"
ESP_ERROR_CHECK(tab5_init(NULL));   // display, touch, keyboard, IMU, clock
```

Order: SDIO D3 release → I2C + expanders + safe pin state → panel reset → display → touch →
IMU → keyboard task → clock from the RTC. `tab5_config_t` turns parts off.
Not started here: Wi-Fi (`net_service_start()`), audio (`audio_init()`), camera (`camera_init()`).
