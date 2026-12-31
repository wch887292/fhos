#include <stdio.h>
#include <dirent.h>
#include <string.h>

int main(void)
{
    char buf[128];
    int n, i;

    /* 1) 追加写：两次 fopen("a")，第二次的起点必须是第一次写完之后 */
    FILE *f = fopen("LOG.TXT", "a");
    if (!f) { printf("append open failed\n"); return 1; }
    fprintf(f, "append A pi=%.3f\n", 3.14159);
    fputs("append B\n", f);
    long t = ftell(f);
    fclose(f);
    printf("write 1 done, ftell=%ld\n", t);

    f = fopen("LOG.TXT", "a");
    if (!f) { printf("append reopen failed\n"); return 1; }
    fprintf(f, "append C\n");
    t = ftell(f);
    fclose(f);
    printf("write 2 done, ftell=%ld\n", t);

    /* 2) 读回：应当是 A/B/C 三行累积 */
    f = fopen("LOG.TXT", "r");
    if (!f) { printf("read open failed\n"); return 1; }
    n = 0;
    while (fgets(buf, sizeof buf, f)) { printf("got[%d]: %s", n, buf); n++; }
    fclose(f);
    printf("append ok, lines=%d\n", n);

    /* 3) 目录遍历：走 mingw 的 <dirent.h> */
    DIR *d = opendir("/");
    if (!d) { printf("opendir failed\n"); return 1; }
    {
        struct dirent *de;
        int cnt = 0;
        for (i = 0; i < 10 && (de = readdir(d)) != 0; i++) {
            printf("dir[%d]: %s\n", cnt, de->d_name);
            cnt++;
        }
        closedir(d);
        printf("dir ok, count=%d\n", cnt);
    }
    return 0;
}
