# EXP-0014 | Pass storage validation

EXP-0012 lost 84048 pass rows over twenty runs at one sample per four frames. The previous 16384-row ceiling holds 1024 sampled frames at 16 passes each, or about 24 seconds at 170 FPS. Timing still runs after overflow, but exporting only the beginning of a run biases interval attribution.

Build 612725f allocates 98304 rows before starting the clock only for pass-enabled jobs. This accommodates 60 s at 260 FPS with 24 intervals every fourth frame. Higher rates and longer runs can still overflow. Check rows_dropped_buffer_full before analysis. Increased memory use applies only to diagnostic jobs.

One hidden B580 run with pass-timing+counters every four frames, 15 s settle, 5 s warmup and 30 s measurement captured 5397 frames, 1349 sampled frames and 21584 pass rows. Zero dropped rows and zero invalid timestamp samples. This validates storage, not overhead. Restore the prior lab JAR for rollback. The original JAR was restored after the test.
