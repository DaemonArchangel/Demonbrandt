# Hardware log validation (M2c11–M2c16)

Run on your PC with Python 3.10+ (no extra packages):
```sh
python3 switch/validation/validate.py 16 demonbrandt-boot.log demonbrandt-boot-stderr.log --json m2c16-report.json
```

Run each diagnostic separately through title takeover at stock clocks. Copy both original SD files before launching the next NRO: filenames are overwritten. Keep the NRO SHA256SUMS and its exact CI artifact ID alongside your raw logs. A checker PASS is not a substitute for inspecting hardware behavior, provenance, and unexpected stderr messages. Exit status 0=consistent, 1=validation failed, 2=I/O or argument error. Existing JSON files are never overwritten.

| Milestone | Successful run | Artifact |
|---|---:|---:|
| M2c11 | 47379744390 | 15862837356 |
| M2c12 | 47379744323 | 15861939177 |
| M2c13 | 47379744318 | 15862979083 |
| M2c14 | 47382150470 | 15865286213 |
| M2c15 | 47385962396 | 15866708153 |
| M2c16 | 47389275761 | 15869990989 |

Unit tests use fabricated **test-only** records. They are not hardware results. The checker assumes the existing diagnostic print formats; report mismatches rather than relaxing the assertions without inspecting the actual source and bytes.
