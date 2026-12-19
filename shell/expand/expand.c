/**
 * @file expand.c
 * @brief EXPAND.EXE: w16's file expander, the DOS program
 *        that expands Windows 3.1's SZDD-compressed distribution files
 *        (*.??_) and copies files that are not compressed.
 *
 *   EXPAND [-r] Source Destination
 *   EXPAND -r Source [Destination]
 *
 * -r (or /r, any case) names each expanded file by the source's name with
 * its last character the one the SZDD header keeps (a 0 there: the
 * trailing '_' dropped); its destination is then optional (the current
 * directory). Source may be several names and DOS wildcards. With more
 * than one source and no -r, the destination must be a directory. Without
 * enough arguments EXPAND asks for the compressed file and the expanded
 * file (or, with -r, the destination), reading the answers from its input.
 *
 * The SZDD format: a 14-byte header (signature 53 5A 44 44 88 F0 27 33,
 * compression mode 'A', the name's last character, the expanded length),
 * then LZSS: control bytes whose bits, low first, say literal (1) or a
 * back-reference (0: two bytes, a 12-bit position in a 4096-byte ring
 * filled with spaces and written from 4096 - 16 on, and a length - 3 in
 * the low nibble of the second).
 *
 * The messages, their order, the lowercase names and the blank lines
 * between files are Windows 3.1's EXPAND.EXE's, observed with it under
 * DOSBox (tests/expandrun.sh): each on standard output, but for an
 * unknown compression scheme and an output file that cannot be made,
 * which it does not write there (the console here). With several files,
 * a total counts the files expanded. "Cannot expand a file onto itself"
 * and an output file that cannot be made end with exit code 0, an input
 * file that cannot be opened with 1; an unknown scheme leaves an empty
 * output file, as there. The output file gets the source's date and time.
 * UNVERIFIED: Windows 3.1's messages and behaviour in its interactive
 * mode (it reads the console, not its input), for "-r" with a source that
 * does not end in '_', for several sources without -r and a destination
 * that is not a directory, and whether copied files count in the total
 * (here: not).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <direct.h>
#include "w16ver.h"

#define RING    4096
#define BUFSZ   4096

static const unsigned char szdd_sig[8] = { 'S', 'Z', 'D', 'D', 0x88, 0xF0, 0x27, 0x33 };

static int opt_rename;          /* -r */
static int nfiles;              /* files expanded (the total's) */
static long tot_in, tot_out;
static int nshown;              /* files reported so far (blank lines) */

static unsigned char ibuf[BUFSZ], obuf[BUFSZ];
static unsigned ipos, ilen, opos;
static int ifd, ofd;
static unsigned char ring[RING];

/**
 * @brief A message on the console (not standard output: Windows 3.1's
 *        EXPAND writes these errors where a redirection does not reach).
 * @param fmt @param s printf's format and its string
 */
static void con_msg(const char *fmt, const char *s)
{
    FILE *f = fopen("CON", "w");
    if (!f)
        f = stderr;
    fprintf(f, fmt, s);
    if (f != stderr)
        fclose(f);
}

/**
 * @brief A name as EXPAND prints it: lowercase.
 * @param s the name (changed in place)
 * @return s
 */
static char *lower(char *s)
{
    char *p;
    for (p = s; *p; p++)
        *p = (char)tolower((unsigned char)*p);
    return s;
}

/** @brief The next input byte. @return it, or -1 at the end */
static int getb(void)
{
    if (ipos == ilen) {
        int n = read(ifd, ibuf, BUFSZ);
        if (n <= 0)
            return -1;
        ilen = (unsigned)n;
        ipos = 0;
    }
    return ibuf[ipos++];
}

/** @brief The output buffer written. @return 0, or -1 if the disk is full */
static int flush_out(void)
{
    if (opos && write(ofd, obuf, opos) != (int)opos)
        return -1;
    opos = 0;
    return 0;
}

/** @brief One output byte. @param c it @return 0, or -1 if the disk is full */
static int putb(int c)
{
    obuf[opos++] = (unsigned char)c;
    return opos == BUFSZ ? flush_out() : 0;
}

/**
 * @brief The LZSS data after an SZDD header, expanded to the output.
 * @return the bytes written, or -1 if the disk is full
 */
static long lzss(void)
{
    unsigned pos = RING - 16, i;
    long n = 0;
    int ctl, bit, c, c2;
    memset(ring, ' ', RING);
    for (;;) {
        if ((ctl = getb()) < 0)
            break;
        for (bit = 0; bit < 8; bit++) {
            if (ctl & (1 << bit)) {
                if ((c = getb()) < 0)
                    goto done;
                ring[pos] = (unsigned char)c;
                pos = (pos + 1) & (RING - 1);
                if (putb(c))
                    return -1;
                n++;
            } else {
                unsigned off, len;
                if ((c = getb()) < 0 || (c2 = getb()) < 0)
                    goto done;
                off = (unsigned)c | ((unsigned)(c2 & 0xF0) << 4);
                len = (unsigned)(c2 & 0x0F) + 3;
                for (i = 0; i < len; i++) {
                    c = ring[(off + i) & (RING - 1)];
                    ring[pos] = (unsigned char)c;
                    pos = (pos + 1) & (RING - 1);
                    if (putb(c))
                        return -1;
                    n++;
                }
            }
        }
    }
done:
    return flush_out() ? -1 : n;
}

/**
 * @brief Whether a path names an existing directory.
 * @param p the path
 * @return 1 if so
 */
static int is_dir(const char *p)
{
    struct stat st;
    size_t n = strlen(p);
    if (!n)
        return 0;
    if (p[n - 1] == '\\' || p[n - 1] == ':')
        return 1;
    return stat(p, &st) == 0 && (st.st_mode & S_IFDIR);
}

/**
 * @brief A directory and a name joined.
 * @param out the result (_MAX_PATH bytes)
 * @param dir the directory ("" for none)
 * @param name the name
 */
static void join(char *out, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    if (!n) {
        strcpy(out, name);
        return;
    }
    strcpy(out, dir);
    if (dir[n - 1] != '\\' && dir[n - 1] != ':')
        strcat(out, "\\");
    strcat(out, name);
}

/**
 * @brief One file expanded (or copied).
 * @param src the source path, as EXPAND shows it
 * @param dest the destination: a directory (to_dir 1) or a file
 * @param to_dir 1 if dest is a directory
 * @return 0, or 1 if the input file could not be opened
 */
static int expand_one(const char *src, const char *dest, int to_dir)
{
    unsigned char hdr[14];
    char name[_MAX_PATH], out[_MAX_PATH], fs[_MAX_PATH], fd[_MAX_PATH];
    char shown_src[_MAX_PATH];
    const char *base;
    unsigned date, time;
    long in_len, out_len;
    int n, szdd;

    strcpy(shown_src, src);
    lower(shown_src);
    if (nshown++)
        printf("\n");
    ifd = open(src, O_RDONLY | O_BINARY);
    if (ifd < 0) {
        printf("Can't open input file: %s.\n", shown_src);
        return 1;
    }
    n = read(ifd, hdr, sizeof hdr);
    szdd = n == (int)sizeof hdr && !memcmp(hdr, szdd_sig, 8);
    base = strrchr(src, '\\');
    if (!base)
        base = strrchr(src, ':');
    base = base ? base + 1 : src;
    strcpy(name, base);
    if (opt_rename && szdd) {
        size_t l = strlen(name);
        if (l && name[l - 1] == '_') {
            if (hdr[9])
                name[l - 1] = (char)hdr[9];
            else
                name[l - 1] = 0;
        }
    }
    if (to_dir)
        join(out, dest, name);
    else
        strcpy(out, dest);
    lower(out);
    if (_fullpath(fs, src, sizeof fs) && _fullpath(fd, out, sizeof fd) && !stricmp(fs, fd)) {
        printf("Cannot expand a file onto itself: %s.\n", shown_src);
        close(ifd);
        return 0;
    }
    printf(szdd ? "Expanding %s to %s.\n" : "Copying %s to %s.\n", shown_src, out);
    fflush(stdout);
    _dos_getftime(ifd, &date, &time);
    in_len = filelength(ifd);
    ofd = open(out, O_WRONLY | O_BINARY | O_CREAT | O_TRUNC, S_IREAD | S_IWRITE);
    if (ofd < 0) {
        con_msg("Can't create output file: %s.\r\n", out);
        close(ifd);
        return 0;
    }
    ipos = ilen = opos = 0;
    if (szdd && hdr[8] != 'A') {
        con_msg("Unrecognized compression scheme: %s.\r\n", shown_src);
        close(ofd);
        close(ifd);
        return 0;
    }
    if (szdd) {
        out_len = lzss();
    } else {
        /* not compressed: the whole file copied, from its start */
        lseek(ifd, 0L, SEEK_SET);
        out_len = 0;
        for (;;) {
            int r = read(ifd, ibuf, BUFSZ);
            if (r <= 0)
                break;
            if (write(ofd, ibuf, r) != r) {
                out_len = -1;
                break;
            }
            out_len += r;
        }
    }
    if (out_len < 0) {
        con_msg("Not enough disk space for %s.\r\n", out);
        close(ofd);
        close(ifd);
        remove(out);
        return 0;
    }
    _dos_setftime(ofd, date, time);
    close(ofd);
    close(ifd);
    if (szdd) {
        printf("%s: %ld bytes expanded to %ld bytes, %d%% increase.\n", shown_src, in_len, out_len,
               in_len ? (int)((out_len - in_len) * 100L / in_len) : 0);
        nfiles++;
        tot_in += in_len;
        tot_out += out_len;
    } else {
        printf("%s: %ld bytes copied.\n", shown_src, out_len);
    }
    return 0;
}

/**
 * @brief Each file a source names (wildcards matched) expanded.
 * @param spec the source
 * @param dest the destination
 * @param to_dir 1 if dest is a directory
 * @param count 1: only count the files (the to_dir check), 0: expand them
 * @return the files it names (counting), or 1 when one could not be opened
 */
static int each_file(const char *spec, const char *dest, int to_dir, int count)
{
    struct find_t f;
    char dir[_MAX_PATH], path[_MAX_PATH];
    const char *p;
    int n = 0, rc = 0;
    p = strrchr(spec, '\\');
    if (!p)
        p = strrchr(spec, ':');
    if (p) {
        memcpy(dir, spec, (size_t)(p - spec + 1));
        dir[p - spec + 1] = 0;
    } else
        dir[0] = 0;
    if (_dos_findfirst(spec, _A_NORMAL | _A_RDONLY | _A_ARCH, &f)) {
        if (count)
            return 1;           /* (reported as it is opened) */
        return expand_one(spec, dest, to_dir);
    }
    do {
        n++;
        if (!count) {
            strcpy(path, dir);
            strcat(path, f.name);
            rc |= expand_one(path, dest, to_dir);
        }
    } while (!_dos_findnext(&f));
    return count ? n : rc;
}

/**
 * @brief A line read from the input, its newline dropped.
 * @param prompt what to ask
 * @param b the buffer (_MAX_PATH bytes)
 * @return b, or NULL at the end of the input or for an empty answer
 */
static char *ask(const char *prompt, char *b)
{
    size_t n;
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(b, _MAX_PATH, stdin))
        return NULL;
    n = strlen(b);
    while (n && (b[n - 1] == '\n' || b[n - 1] == '\r' || b[n - 1] == ' '))
        b[--n] = 0;
    return n ? b : NULL;
}

/**
 * @brief EXPAND's command line.
 * @param argc @param argv the arguments
 * @return 0, or 1 when a file could not be opened or the arguments were
 *         wrong
 */
int main(int argc, char **argv)
{
    static char src_in[_MAX_PATH], dst_in[_MAX_PATH];
    char *srcs[64];
    int nsrc = 0, i, rc = 0, to_dir, total;
    const char *dest = "";

    printf("w16 Expand, version " W16_VERSION "\n"
           "Public domain (CC0 1.0).\n\n");
    for (i = 1; i < argc; i++) {
        if ((argv[i][0] == '-' || argv[i][0] == '/') && toupper((unsigned char)argv[i][1]) == 'R' && !argv[i][2])
            opt_rename = 1;
        else if ((argv[i][0] == '-' || argv[i][0] == '/') && argv[i][1]) {
            printf("Usage: EXPAND [-r] Source Destination\n"
                   "       EXPAND -r Source [Destination]\n");
            return 1;
        } else if (nsrc < 64)
            srcs[nsrc++] = argv[i];
    }
    if (opt_rename) {
        /* the last name the destination when it is a directory */
        if (nsrc >= 2 && is_dir(srcs[nsrc - 1]))
            dest = srcs[--nsrc];
        if (!nsrc) {
            if (!ask("Enter the location and name of the compressed file,\n"
                     "for example A:\\HIMEM.SY_.\nCompressed file: ", src_in))
                return 1;
            srcs[nsrc++] = src_in;
            if (ask("Enter the directory for the expanded file (Enter: the current one).\n"
                    "Destination: ", dst_in))
                dest = dst_in;
        }
        to_dir = 1;
    } else {
        if (nsrc == 0) {
            if (!ask("Enter the location and name of the compressed file,\n"
                     "for example A:\\HIMEM.SY_.\nCompressed file: ", src_in))
                return 1;
            srcs[nsrc++] = src_in;
        }
        if (nsrc == 1) {
            if (!ask("Enter the location and name for the expanded file,\n"
                     "for example C:\\WINDOWS\\HIMEM.SYS.\nExpanded file: ", dst_in))
                return 1;
            srcs[nsrc++] = dst_in;
        }
        dest = srcs[--nsrc];
        to_dir = is_dir(dest);
        if (!to_dir) {
            for (i = 0, total = 0; i < nsrc; i++)
                total += each_file(srcs[i], dest, 0, 1);
            if (total > 1) {
                char d[_MAX_PATH];
                strcpy(d, dest);
                printf("The destination must be a directory for more than one file: %s.\n", lower(d));
                return 1;
            }
        }
    }
    for (i = 0; i < nsrc; i++)
        rc |= each_file(srcs[i], dest, to_dir, 0);
    if (nshown > 1)
        printf("\nTotal increase: %d files, %ld bytes expanded to %ld bytes, %d%% increase.\n", nfiles, tot_in,
               tot_out, tot_in ? (int)((tot_out - tot_in) * 100L / tot_in) : 0);
    return rc;
}
