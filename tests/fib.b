/* fib.b — Iterative Fibonacci in B
 * Tests: auto declarations, while loop, assignment, arithmetic
 */
fib(n)
{
    auto a, b, tmp, i;
    if (n <= 0) return(0);
    if (n == 1) return(1);
    a = 0;
    b = 1;
    i = 2;
    while (i <= n) {
        tmp = a + b;
        a   = b;
        b   = tmp;
        ++i;
    }
    return(b);
}

main()
{
    extrn printf, fib;
    auto i;
    i = 0;
    while (i <= 15) {
        printf("fib(%d) = %d*n", i, fib(i));
        ++i;
    }
    return(0);
}
