# Model card: vessel-logreg-v1

EchoDock's only learned component is a tiny vessel-confidence model. It runs at
5 Hz inside `scan_planner`, is compiled into the target binary as constant
weights, and has no path to the force controller or the safety supervisor.

## Purpose

The deterministic template matcher (`eg_image_vessel`) is the primary vessel
detector. After it proposes a candidate, `eg_image_vessel_ml` extracts an
8-feature patch descriptor at that candidate and asks the model for a second
opinion. The planner uses the result only as a **veto**: if the learned
probability is below 0.20, an apparent detection is treated as no vessel. A
high learned score cannot create a lock by itself. This reduces false locks on
speckle and fascial layers without letting a model command motion.

## Model

- Type: binary logistic regression (8 inputs, 1 bias).
- Output: probability in [0, 1] that the patch is a centred vessel.
- Size: 9 doubles, compiled into `src/core/eg_ml_model.h`.
- Runtime cost: one dot product per planner tick, only when the template
  matcher already found a candidate.
- No dynamic allocation, no Python, no network access on target.

| Feature | Meaning |
|---|---|
| `f0` | mean inner-lumen intensity (3 radii) |
| `f1` | mean wall/ring intensity (4 radii) |
| `f2` | ring/lumen contrast |
| `f3` | circular symmetry of the ring (1 - normalized std) |
| `f4` | horizontal intensity gradient at the candidate |
| `f5` | vertical intensity gradient at the candidate |
| `f6` | background speckle standard deviation |
| `f7` | absolute ring/lumen intensity difference |

Trained weights (folded into raw-feature space):

| Term | Value |
|---|---:|
| bias | -2.70869416 |
| `f0` | 3.99877963 |
| `f1` | 8.74542730 |
| `f2` | 5.87485824 |
| `f3` | -2.71497209 |
| `f4` | -1.73896442 |
| `f5` | -25.19288080 |
| `f6` | -50.92755960 |
| `f7` | 7.89664574 |

## Data

- Source: `tools/ml_dataset.c`, which renders frames with the same
  `eg_image_render()` used by the host simulator and the QNX target.
- Frames: 4,000 random phantom poses, coupling, vessel radius and lateral
  position; 15% of frames place the vessel outside the sector.
- Patches: one positive near the true vessel (sub-millimetre jitter) and four
  negatives per frame (offset or random). 19,386 labelled rows in total.
- Split: 80% train (15,508), 20% validation (3,878), fixed seed 20261210.
- Training: full-batch gradient descent, 2,200 epochs, learning rate 0.5,
  L2 1e-4, features standardized then folded back into raw weights.
- Reproduce:

  ```sh
  make ml-dataset
  python3 tools/train_vessel_model.py
  ```

  The trainer refuses to write weights if validation accuracy is below 90%.

## Validation results

| Metric | Value |
|---|---:|
| Accuracy | 0.9685 |
| Precision | 0.8797 |
| Recall | 0.9536 |
| True positives | 658 |
| True negatives | 3,098 |
| False positives | 90 |
| False negatives | 32 |

Training accuracy was 0.9674, so the validation result is not a memorized
table. The model is trained and evaluated on the synthetic phantom only.

## Limits

- **Synthetic distribution.** The model has never seen patient data or a real
  ultrasound front end. Its accuracy says the pipeline is coherent, not that it
  is clinically valid.
- **Not a diagnostic device.** EchoDock is a research prototype. The model
  detects a phantom vessel; it does not classify pathology.
- **Bounded authority.** The model cannot command force, change a target, or
  suppress a safety trip. Removing it degrades search quality, not safety.
- **Distribution shift.** A real probe would require recollecting features and
  retraining; the C feature definition is the shared contract that prevents
  train/serve skew.
- **Small model by design.** This is intentionally not a deep network. A larger
  model would add latency and make the behaviour harder to explain without
  improving the safety argument.

## Provenance

- Model name: `vessel-logreg-v1`
- Training date: 2026-12-10
- Trainer: `tools/train_vessel_model.py`
- Weights: `src/core/eg_ml_model.h` (generated; do not edit by hand)
- Feature extraction: `eg_image_features()` in `src/core/eg_image.c`
- Decision point: `eg_planner_step_ml()` in `src/core/eg_planner.c`
