/**
 * @file netrun.c
 * @brief NETRUN.EXE, a test program (DOS): carries out command lines and
 * writes down what each prints and the code it ends with (tests/net/netcmp.sh,
 * for NET.EXE).
 *
 *   NETRUN SCRIPT OUTPUT
 *
 * A line of the script: a program with its path, a blank, its command tail as
 * it is given to it. "< TEXT" before one: what it reads (| for Enter); else
 * NUL. "# ..." goes to the output as it is; "@show FILE" a file's bytes,
 * "@del FILE" deletes one, "@wait N" waits N seconds, "@end" ends.
 */
#include <dos.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int out;                         /* the output's handle */

static void put(const char *s) { write(out, s, strlen(s)); }

/** @brief Runs a program with its output (both) and its input redirected. @return its
 * code, or -1 and DOS's error in _doserrno */
static int run(const char *prog, const char *tail, const char *input)
{
    static char block[130];
    static unsigned char fcb[16];
    struct { unsigned env; char far *tail; void far *f1, far *f2; } p;
    union REGS r;
    struct SREGS s;
    int in, k0 = dup(0), k1 = dup(1), k2 = dup(2), code;
    in = open(input, O_RDONLY | O_BINARY);
    dup2(in, 0);
    close(in);
    dup2(out, 1);
    dup2(out, 2);
    block[0] = (char)sprintf(block + 1, "%.126s", tail);
    block[block[0] + 1] = '\r';
    p.env = 0;
    p.tail = block;
    p.f1 = p.f2 = fcb;
    segread(&s);
    r.x.ax = 0x4B00;
    r.x.dx = (unsigned)prog;
    r.x.bx = (unsigned)&p;
    s.es = s.ds;
    intdosx(&r, &r, &s);
    if (r.x.cflag)
        code = -(int)r.x.ax;
    else {
        r.h.ah = 0x4D;
        intdos(&r, &r);
        code = r.x.ax;
    }
    dup2(k0, 0); dup2(k1, 1); dup2(k2, 2);
    close(k0); close(k1); close(k2);
    return code;
}

/** @brief A file's bytes, sixteen in a line. */
static void show(const char *name)
{
    unsigned char b[16];
    char s[80];
    int f = open(name, O_RDONLY | O_BINARY), n, i;
    unsigned at = 0;
    if (f < 0) {
        put("(not there)\r\n");
        return;
    }
    while ((n = read(f, b, 16)) > 0) {
        sprintf(s, "%04x", at);
        for (i = 0; i < n; i++)
            sprintf(s + strlen(s), " %02x", b[i]);
        put(strcat(s, "\r\n"));
        at += n;
    }
    close(f);
}

int main(int argc, char **argv)
{
    static char line[256], input[64];
    char *p, s[40];
    FILE *f;
    int code, k;
    if (argc < 3 || !(f = fopen(argv[1], "r")))
        return 1;
    out = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, S_IREAD | S_IWRITE);
    strcpy(input, "NUL");
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0])
            continue;
        put(line);
        put("\r\n");
        if (line[0] == '#')
            continue;
        if (line[0] == '<') {
            for (p = line + 2; *p; p++)
                if (*p == '|') *p = '\r';
            k = open("C:\\NETRUN.IN", O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, S_IREAD | S_IWRITE);
            for (p = line + 2; *p; p++) {
                write(k, p, 1);
                if (*p == '\r') write(k, "\n", 1);
            }
            close(k);
            strcpy(input, "C:\\NETRUN.IN");
            continue;
        }
        if (!strncmp(line, "@end", 4))
            break;
        if (!strncmp(line, "@show ", 6)) { show(line + 6); continue; }
        if (!strncmp(line, "@wait ", 6)) { sleep(atoi(line + 6)); continue; }
        if (!strncmp(line, "@del ", 5)) { remove(line + 5); continue; }
        for (p = line; *p && *p != ' '; p++) ;
        k = *p;
        *p = 0;
        s[0] = ' ';
        if (k) *p = ' ';
        {
            static char prog[80], tail[200];
            sprintf(prog, "%.*s", (int)(p - line), line);
            strcpy(tail, p);            /* (with the blank before it, as COMMAND.COM gives it) */
            code = run(prog, tail, input);
        }
        sprintf(s, code < 0 ? "= not run, error %d\r\n" : "= %d\r\n", code < 0 ? -code : code);
        put(s);
        close(out);                     /* (what is there is there, should the next one not come back) */
        out = open(argv[2], O_WRONLY | O_APPEND | O_BINARY);
        strcpy(input, "NUL");
    }
    put("# end\r\n");
    close(out);
    return 0;
}
