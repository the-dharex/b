/* ops.b — Test ALL original B operators
 * Especially the original compound assignments: =+, =-, =*, =/, etc.
 * These are NOT +=, -=; they are the original 1969-1972 B style.
 * Note: B has no hex literals (0x...). Uses decimal and octal (0...).
 */
main()
{
    extrn printf;
    auto x, y, result;

    /* Basic arithmetic */
    x = 10;
    y = 3;
    printf("x=%d y=%d*n", x, y);
    printf("x+y = %d*n",  x + y);
    printf("x-y = %d*n",  x - y);
    printf("x*y = %d*n",  x * y);
    printf("x/y = %d*n",  x / y);
    printf("x mod y = %d*n", x % y);

    /* Original B compound assignments (=op) */
    result = 100;
    result =+ 5;
    printf("after =+5:  %d*n", result);
    result =- 10;
    printf("after =-10: %d*n", result);
    result =* 2;
    printf("after =*2:  %d*n", result);
    result =/ 5;
    printf("after =/5:  %d*n", result);
    result =% 7;
    printf("after mod 7: %d*n", result);

    /* Bitwise — using octal (valid in B) */
    x = 0377;
    x =& 017;
    printf("0377 =& 017: %d*n", x);
    x =| 0360;
    printf("then =| 0360: %d*n", x);
    x =^ 0252;
    printf("then =^ 0252: %o (octal)*n", x);

    /* Shift */
    x = 1;
    x =<< 4;
    printf("1 =<< 4: %d*n", x);
    x =>> 2;
    printf("then =>> 2: %d*n", x);

    /* Increment/decrement */
    x = 5;
    printf("x++ gives: %d*n", x++);
    printf("x after:   %d*n", x);
    x = 5;
    printf("++x gives: %d*n", ++x);

    /* Ternary */
    x = 42;
    y = (x > 10) ? 1 : 0;
    printf("42>10 ? 1:0 = %d*n", y);

    /* Logical */
    printf("1&&1=%d 1&&0=%d 0||1=%d*n", 1&&1, 1&&0, 0||1);

    /* Comparison */
    printf("3<5=%d 5<3=%d 3==3=%d 3!=4=%d*n",
           3<5, 5<3, 3==3, 3!=4);

    return(0);
}
