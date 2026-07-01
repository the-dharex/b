/* vectors.b — Tests vector and pointer semantics in B.
 * B vectors: auto v[N] → v is an ADDRESS to N+1 consecutive words
 * Accessing elements: v[i] or *(v + i*sizeof(word))
 */

/* Global vector with initializers */
table[] 10 20 30 40 50;

sum(vec, n)
{
    auto i, total;
    total = 0;
    i = 0;
    while (i < n) {
        total =+ vec[i];
        ++i;
    }
    return(total);
}

reverse(vec, n)
{
    auto i, j, tmp;
    i = 0;
    j = n - 1;
    while (i < j) {
        tmp    = vec[i];
        vec[i] = vec[j];
        vec[j] = tmp;
        ++i;
        --j;
    }
}

main()
{
    extrn printf, table, sum, reverse;
    auto v[10], i;

    /* Fill local vector */
    i = 0;
    while (i < 10) {
        v[i] = i * i;
        ++i;
    }

    /* Print squares */
    printf("Squares: ");
    i = 0;
    while (i < 10) {
        printf("%d ", v[i]);
        ++i;
    }
    printf("*n");

    /* Sum */
    printf("Sum of squares: %d*n", sum(v, 10));

    /* Global table */
    printf("table sum: %d*n", sum(table, 5));

    /* Reverse local vector */
    reverse(v, 10);
    printf("Reversed: ");
    i = 0;
    while (i < 10) {
        printf("%d ", v[i]);
        ++i;
    }
    printf("*n");

    /* Pointer arithmetic with * operator */
    auto ptr;
    ptr = v;          /* ptr = address of v[0] */
    printf("*ptr = %d (should be 81)*n", *ptr);

    return(0);
}
