# EXP-0013 | Synthetic visibility aggregation

Run arcgl_microbench --visibility-csv <ignored-local-file> on B580. The optional isolated 4.6 WGL context is hidden. Exit 6 means unsupported hardware, shader or validation failure. Accept only a complete CSV after exit 0. No changes to default suites or Minecraft.

Hypothesis: grouping equal destinations can reduce contention. The synthetic case rasterizes 2304 overlapping rectangles at 1280x720. Both programs use atomic OR for defined simultaneous updates. One adds subgroup voting and a ballot to select one non-helper writer when the destination is uniform. Before each batch a separate validation draw checks every expected entry plus a zero sentinel. Samples use delayed elapsed queries and barriers. No Voxy resources or code are modified.

Local build 985045f, Intel Arc B580 driver 32.0.101.8991, 20 ABBA-ordered batches, 12 samples of three draws after four warmups. Median of batch GPU medians was 87.2141 ms for the atomic baseline and 3.3072 ms with aggregation. Both passed the mask check. This intentionally extreme contention case uses atomics where the inspected Voxy fragment path uses simple stores. It also lacks real depth rejection, geometry distribution and temporal history. Do not extrapolate a gain. Discard as an application optimization. Retain the isolated stress test only.
