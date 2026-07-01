# bcomp

bcomp es un compilador para el lenguaje B, un lenguaje de programación temprano desarrollado por Ken Thompson. Permite escribir programas fuente en B, compilarlos y generar ejecutables o código intermedio para su ejecución.

## Cómo usarlo

1. Escribe tu programa fuente en un archivo con extensión .b.
2. Compila el proyecto con CMake.
3. Ejecuta el compilador sobre el archivo fuente.

## Compilación

Desde la raíz del proyecto:

```bash
cmake -S . -B build
cmake --build build
```

## Dependencias

- CMake
- Un compilador de C++ compatible con C++17
- GCC/Clang/MSVC

## Ejemplo

```c
/* La siguiente función imprime un número no negativo, n, en
   base b, donde 2<=b<=10. Esta rutina utiliza el hecho de
   que en el juego de caracteres ASCII, los dígitos 0 a 9
   tienen valores de código secuenciales.
 */

printn(n,b) {
        extern putchar;
        auto a;

        if(a=n/b) /* asignación, no comprobación de igualdad */
                printn(a, b); /* recursivo */
        putchar(n%b + '0');
}
```
