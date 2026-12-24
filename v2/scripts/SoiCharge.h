/* DD CAPMOD=3: evaluate the same charge functions in powers of the
 * root increment d = sqrt(phi+v)-sqrt(phi). Direct subtraction loses
 * significant digits near cutoff, which dQ/dt amplifies. Keep the
 * kernel's rounded coefficient, including its effect on the linear term.
 * These helpers are compiled only into the optional qualification module. */
static double dd_partition(double g, double k, double a, double s, double v, double coeff)
{
    const double d = v / (s + a);
    const double cube = d * (3.0 * a * s + d * d);
    return v * (g - 0.5 * v) - k * (d * d * (a + (2.0 / 3.0) * d)
        + (coeff - 2.0 / 3.0) * cube);
}

static double dd_bulk_moment(double g, double k, double a, double s, double v, double coeff)
{
    const double d = v / (s + a);
    const double cube = d * (3.0 * a * s + d * d);
    /* Expand the third and fifth power differences before subtracting
     * the depletion terms. Both polynomials start at second order. */
    const double body = a * a + d * ((4.0 / 3.0) * a + 0.5 * d);
    const double channel = 2.0 * a * a * a + d * ((10.0 / 3.0) * a * a
        + d * (2.0 * a + 0.4 * d));
    return k * (cube * (coeff * g + (coeff - 2.0 / 3.0) * a * (k + a))
        - d * d * (k * body + channel));
}
