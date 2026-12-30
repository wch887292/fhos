#include <stdio.h>

int main(void)
{
    FILE *f = fopen("OUT.TXT", "w");
    char buf[128];
    int n = 0;

    if (!f) { printf("1.8.6: open-w fail\n"); return 1; }
    fprintf(f, "line1 pi=%.3f hex=%04x neg=%d\n", 3.14159, 0xbeef, -7);
    fputs("line2 from fputs\n", f);
    fclose(f);
    printf("1.8.6: write done\n");

    f = fopen("OUT.TXT", "r");
    if (!f) { printf("1.8.6: open-r fail\n"); return 2; }
    while (fgets(buf, sizeof buf, f)) { printf("got(%d): %s", n++, buf); }
    fclose(f);

    printf("file io ok, lines=%d\n", n);
    return 0;
}
