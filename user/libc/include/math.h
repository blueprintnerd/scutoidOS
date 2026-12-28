#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#define M_PI 3.14159265358979323846
double fabs(double x);
double floor(double x);
double ceil(double x);
double sqrt(double x);
double fmod(double x, double y);
double sin(double x);
double cos(double x);
double tan(double x);
double atan(double x);
double atan2(double y, double x);
double pow(double x, double y);     // x can't be negative, unless y is a whole number
#ifdef __cplusplus
}
#endif
