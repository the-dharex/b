/* fileio.b — Test B compiler file I/O operations
 * Uses openw, openr, read, write, close, length, and char manipulation.
 */

main()
{
    extrn printf, openw, openr, write, read, close, length, lchar;
    auto fd, filename, msg, n, bytes_read;
    auto buffer[30]; /* Allocates 31 words (124 or 248 bytes depending on arch) */

    filename = "b_test_output.txt";
    msg = "Hello, file I/O world!*nThis file was written by a Thompson B compiler in C++23.*nTesting 1, 2, 3...*n";

    /* ── WRITE ── */
    printf("Opening '%s' for writing...*n", filename);
    fd = openw(filename, 0);
    if (fd < 0) {
        printf("Error: Failed to open file for writing!*n");
        return(1);
    }

    n = length(msg);
    printf("Writing %d bytes to file (fd = %d)...*n", n, fd);
    
    write(fd, msg, n);
    close(fd);
    printf("File written and closed.*n*n");

    /* ── READ ── */
    printf("Opening '%s' for reading...*n", filename);
    fd = openr(filename, 0);
    if (fd < 0) {
        printf("Error: Failed to open file for reading!*n");
        return(1);
    }

    printf("Reading up to 100 bytes from file (fd = %d)...*n", fd);
    /* Read into our local vector 'buffer' */
    bytes_read = read(fd, buffer, 100);
    close(fd);

    printf("Read %d bytes successfully.*n", bytes_read);

    /* The file doesn't store a null terminator, so we manually add it using lchar() 
     * to safely print it as a string with printf. */
    lchar(buffer, bytes_read, 0);

    printf("File contents:*n");
    printf("----------------------------------------*n");
    printf("%s", buffer);
    printf("----------------------------------------*n");

    return(0);
}
