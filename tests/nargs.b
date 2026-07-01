/* nargs.b — Test the nargs() compiler built-in
 * nargs() returns the number of arguments passed to the current function.
 */

test_args(a, b, c) {
    extrn printf;
    auto n;
    n = nargs();
    printf("Received %d arguments*n", n);
    return(n);
}

main() {
    extrn printf, test_args;
    
    printf("Calling with 0 args:*n");
    test_args();
    
    printf("Calling with 1 arg:*n");
    test_args(10);
    
    printf("Calling with 3 args:*n");
    test_args(10, 20, 30);
    
    printf("Calling with 5 args:*n");
    test_args(1, 2, 3, 4, 5);
    
    return(0);
}
