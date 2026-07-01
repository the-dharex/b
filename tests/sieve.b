/* sieve.b — Sieve of Eratosthenes in B
 * Tests: vectors, indexing, nested loops, original B vector semantics
 * auto v[N]: v holds the ADDRESS of the first of N+1 words
 */
main()
{
    extrn printf;
    auto sieve[1000], i, j, count;

    /* Initialize: 1 = prime candidate */
    i = 2;
    while (i <= 1000) {
        sieve[i] = 1;
        ++i;
    }

    /* Sieve */
    i = 2;
    while (i <= 1000) {
        if (sieve[i]) {
            j = i + i;
            while (j <= 1000) {
                sieve[j] = 0;
                j =+ i;
            }
        }
        ++i;
    }

    /* Print primes */
    count = 0;
    i = 2;
    while (i <= 1000) {
        if (sieve[i]) {
            printf("%d ", i);
            ++count;
        }
        ++i;
    }
    printf("*n%d primes below 1000*n", count);
    return(0);
}
