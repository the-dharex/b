/* hello.b — Classic "Hello, World!" in B (Thompson 1972 style)
 * Compile: bcomp -o hello.c hello.b
 * Then:    cc hello.c runtime/brt.c -o hello && ./hello
 */
main()
{
    extrn printf;
    printf("Hello, World!*n");
    return(0);
}
