#include <cstdio>

int odr_translation_unit_a();
int odr_translation_unit_b();

int main()
{
    const int a = odr_translation_unit_a();
    const int b = odr_translation_unit_b();

    if (a != 10)
    {
        std::fprintf(stderr, "unexpected value from translation unit A: %d\n", a);
        return 1;
    }
    if (b != 1)
    {
        std::fprintf(stderr, "unexpected value from translation unit B: %d\n", b);
        return 1;
    }

    std::puts("odr ok");
    return 0;
}
