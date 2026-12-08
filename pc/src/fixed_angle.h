#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/* Angles are in 4096 units per turn. Sine and cosine return Q12 values. */
int vs_core_mathSineQ12(int angle);
int vs_core_mathCosineQ12(int angle);
int vs_core_mathAtan2Angle(int y, int x);

#ifdef __cplusplus
}
#endif
