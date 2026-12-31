// fdlibm's functions: exactly StrictMath's results.
#ifndef FDLIBM_H
#define FDLIBM_H
double fd_sin(double);
double fd_cos(double);
double fd_tan(double);
double fd_asin(double);
double fd_acos(double);
double fd_atan(double);
double fd_cbrt(double);
double fd_exp(double);
double fd_log(double);
double fd_log10(double);
double fd_log1p(double);
double fd_expm1(double);
double fd_sinh(double);
double fd_cosh(double);
double fd_tanh(double);
double fd_atan2(double, double);
double fd_hypot(double, double);
double fd_pow(double, double);
double fd_remainder(double, double);
#endif
