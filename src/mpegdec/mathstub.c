/*
 * Part of ApolloRadio's build of MPEGALibrary. Free software under the GNU
 * Lesser General Public License, version 3 or later (see COPYING.LESSER).
 */
/* sin() for the decoder's table setup, without pulling in libm. */
double sin(double x)
{
    const double PI = 3.14159265358979323846;
    double x2, term, sum;
    int i;
    while (x > PI) x -= 2 * PI;
    while (x < -PI) x += 2 * PI;
    x2 = x * x;
    term = x;
    sum = x;
    for (i = 1; i < 14; i++) {
        term *= -x2 / ((2 * i) * (2 * i + 1));
        sum += term;
    }
    return sum;
}
