| Benchmark | ns / item | Throughput | Noise (CV) |
|---|--:|--:|--:|
| BM_AddRestingLimit/512 | 68.7 | 14.55M/s | 2.0% |
| BM_AddRestingLimit/4096 | 56.4 | 17.73M/s | 0.4% |
| BM_AddRestingLimit/32768 | 54.1 | 18.48M/s | 0.3% |
| BM_AddRestingLimit/262144 | 56.3 | 17.78M/s | 1.8% |
| BM_CancelOrder/512 | 52.0 | 19.23M/s | 0.8% |
| BM_CancelOrder/4096 | 50.4 | 19.83M/s | 0.7% |
| BM_CancelOrder/32768 | 53.0 | 18.87M/s | 0.5% |
| BM_CancelOrder/262144 | 127.9 | 7.82M/s | 2.6% |
| BM_MarketSweep/1 | 80.7 | 12.39M/s | 0.9% |
| BM_MarketSweep/4 | 34.2 | 29.27M/s | 0.6% |
| BM_MarketSweep/16 | 22.9 | 43.76M/s | 2.2% |
| BM_MarketSweep/64 | 20.0 | 50.01M/s | 1.2% |
| BM_MarketSweep/256 | 19.4 | 51.45M/s | 0.6% |
| BM_MarketSweep/1024 | 19.1 | 52.41M/s | 1.8% |
| BM_MatchAtTouch | 26.2 | 38.21M/s | 2.5% |
| BM_MixedWorkload/4096 | 53.4 | 18.73M/s | 1.1% |
| BM_MixedWorkload/32768 | 65.9 | 15.18M/s | 1.1% |
| BM_MixedWorkload/262144 | 78.7 | 12.70M/s | 1.4% |
