#pragma once
// The title's own sine, cosine, exponential and rounding. The host's C library gives other last digits, and the
// game's movement and animation are built on these.
//
// Every multiply-add here rounds twice, as in the reference build. The console rounds once (docs/phase8-baseline.md).

namespace Native
{
    double Sin(double x); // NaN from 220,000,000 on, as in the original
    double Cos(double x);
    double Exp(double x); // infinity above 709.78, 0 below -708.39, a tiny negative number for NaN
    double Floor(double x);
    double Ceil(double x); // +0 for -1 < x < 0, where the C library gives -0
}
