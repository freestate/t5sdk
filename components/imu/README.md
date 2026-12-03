# imu — BMI270 accelerometer (0x68)

| Function | Notes |
|---|---|
| `imu_init()` | Soft reset, uploads the 8 KB Bosch config image (mandatory), ±2 g, 100 Hz. ~250 ms |
| `imu_read_mg(mg)` | Acceleration in milli-g, sensor axes |
| `imu_orientation_update(&changed)` | Debounced landscape / portrait (call ~10 Hz from one task) |

Axes (measured): +X up in landscape, −Y up in portrait, +Z out of the back.
Gyroscope not enabled yet.
