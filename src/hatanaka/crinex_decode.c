/*
 * In-process Hatanaka (CRINEX) decoder.
 *
 * Derived from CRX2RNX ver.4.1.0 by Yuki Hatanaka / Geospatial Information Authority of
 * Japan (RNXCMP). Reference: Hatanaka, Y. (2008), A Compression Format and Tools for GNSS
 * Observation Data, Bulletin of the Geospatial Information Authority of Japan, 55, 21-30.
 * Changes from the original: reads/writes streams instead of stdin/stdout, reports errors
 * through a return code instead of exit(), and holds all state per call.
 */

#include "crinex_decode.h"

#include <ctype.h>
#include <limits.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

#define CRX_OK       0
#define CRX_ERROR    1
#define CRX_WARNING  2

#define CHOP_LF(q,p) p = strchr(q,'\n'); if(p != NULL){if( *(p-1) == '\r' && p>q )p--;*p = '\0';}
#define CHOP_BLANK(q,p) p = strchr(q,'\0');while(*--p == ' ' && p>q);*++p = '\0'

#define MAXSAT    100
#define MAXTYPE   100
#define MAXCLM   2048
#define MAX_BUFF_SIZE 204800
#define MAX_DIFF_ORDER 5

typedef struct clock_format {
    long u[MAX_DIFF_ORDER+1];
    long l[MAX_DIFF_ORDER+1];
} clock_format;

typedef struct data_format {
    long u[MAX_DIFF_ORDER+1];
    long l[MAX_DIFF_ORDER+1];
    int  order;
    int  arc_order;
} data_format;

/* decoder state (reset at the start of every call) */
static FILE *g_in = NULL;
static FILE *g_out = NULL;
static char *g_err = NULL;
static size_t g_errLen = 0;
static jmp_buf g_jmp;
static int g_stop_code = CRX_OK;

static clock_format clk1, clk0;
static data_format dy1[MAXSAT][MAXTYPE], dy0[MAXSAT][MAXTYPE];
static char flag1[MAXSAT][MAXTYPE*2+1], flag[MAXSAT][MAXTYPE*2+1];

static int rinex_version, crinex_version;
static int nsat, ntype, ntype_gnss[UCHAR_MAX], ntype_record[MAXSAT], clk_order, clk_arc_order;
static char ep_top_from, ep_top_to;
static long nl_count;
static int skip;
static int output_overflow;
static int exit_status;
static char out_buff[MAX_BUFF_SIZE], *p_buff;

static void header(void);
static int  put_event_data(char *dline, char *p_event);
static void skip_to_next(char *dline);
static void process_clock(void);
static void set_sat_table(char *p_new, char *p_old, int nsat1, int *sattbl);
static void data(char *p_sat_lst, int *sattbl, char dflag[][MAXTYPE*2]);
static void repair(char *s, char *ds);
static int  getdiff(data_format *y, data_format *dy0, int i0, char *dflag);
static void putfield(data_format *y, char *flag);
static void read_clock(char *dline, long *yu, long *yl);
static void print_clock(long yu, long yl, int shift_clk);
static int  read_chk_line(char *line);
static void error_exit(int error_no, const char *string);
static void no_error_exit(void);

/* Stops decoding and makes crinex_decode() return `code` through longjmp. */
static void stop(int code) {
    g_stop_code = code;
    longjmp(g_jmp, 1);
}

/* True when `line` has `s` starting at column `col` (safe for short lines). */
static int field_is(const char *line, size_t col, const char *s) {
    if (strlen(line) < col) return 0;
    return strncmp(line + col, s, strlen(s)) == 0;
}

static void reset_state(void) {
    memset(&clk1, 0, sizeof clk1);
    memset(&clk0, 0, sizeof clk0);
    memset(dy1, 0, sizeof dy1);
    memset(dy0, 0, sizeof dy0);
    memset(flag1, 0, sizeof flag1);
    memset(flag, 0, sizeof flag);
    rinex_version = 0;
    crinex_version = 0;
    nsat = 0;
    ntype = 0;
    memset(ntype_record, 0, sizeof ntype_record);
    clk_order = 0;
    clk_arc_order = 0;
    ep_top_from = '>';
    ep_top_to = '>';
    nl_count = 0;
    skip = 0;
    output_overflow = 0;
    exit_status = CRX_OK;
    p_buff = out_buff;
}

/*---------------------------------------------------------------------*/
int crinex_decode(FILE* in, FILE* out, char* err, size_t errLen) {
    static char line[MAXCLM] = "";
    static char sat_lst_old[MAXSAT*3];
    static int nsat1 = 0;
    int n = 0;

    char dline[MAXCLM], *p;
    int sattbl[MAXSAT], i, j, *i0;
    size_t offset;
    char dflag[MAXSAT][MAXTYPE*2];
    char *p_event, *p_nsat, *p_satlst, shift_clk;

    g_in = in;
    g_out = out;
    g_err = err;
    g_errLen = errLen;
    if (g_err != NULL && g_errLen > 0) g_err[0] = '\0';

    if (setjmp(g_jmp) != 0) {
        return g_stop_code;
    }

    reset_state();
    line[0] = '\0';
    nsat1 = 0;
    memset(sat_lst_old, 0, sizeof sat_lst_old);

    for (i = 0; i < UCHAR_MAX; i++) ntype_gnss[i] = -1;
    header();
    if (rinex_version == 2) {
        ep_top_from = '&';
        ep_top_to   = ' ';
        p_event   = &dline[28];
        p_nsat    = &line[29];
        p_satlst  = &line[32];
        shift_clk = 1;
        offset = 3;
    } else {
        ep_top_from = '>';
        ep_top_to   = '>';
        p_event   = &dline[31];
        p_nsat    = &line[32];
        p_satlst  = &line[41];
        shift_clk = 4;
        offset = 6;
    }

    while (fgets(dline, MAXCLM, g_in) != NULL) {
        nl_count++;
        CHOP_LF(dline, p);
SKIP:
        if (crinex_version == 3) {
            while (dline[0] == '&') {
                nl_count++;
                if (fgets(dline, MAXCLM, g_in) == NULL) no_error_exit();
                CHOP_LF(dline, p);
            }
        }
        if (dline[0] == ep_top_from) {
            dline[0] = ep_top_to;
            if (*p_event != '0' && *p_event != '1') {
                if (put_event_data(dline, p_event) != 0) skip_to_next(dline);
                goto SKIP;
            }
            line[0] = '\0';
            nsat1 = 0;
        } else if (dline[0] == '\032') {
            no_error_exit();
        }

        /****  read, repair the line  ****/
        repair(line, dline);
        p = &line[offset];
        if (line[0] != ep_top_to || strlen(line) < (26 + offset) || *(p+23) != ' '
            || *(p+24) != ' ' || !isdigit((unsigned char)*(p+25))) {
            skip_to_next(dline);
            goto SKIP;
        }
        CHOP_BLANK(line, p);

        nsat = atoi(p_nsat);
        if (nsat > MAXSAT) error_exit(6, p_nsat);

        set_sat_table(p_satlst, sat_lst_old, nsat1, sattbl);
        if (read_chk_line(dline) != 0) {
            skip_to_next(dline);
            goto SKIP;
        }
        read_clock(dline, clk1.u, clk1.l);
        for (i = 0, i0 = sattbl; i < nsat; i++, i0++) {
            ntype = ntype_record[i];
            if (getdiff(dy1[i], dy0[*i0], *i0, dflag[i]) != 0) {
                skip_to_next(dline);
                goto SKIP;
            }
        }

        /**** print the recovered line(s) ****/
        if (dline[0] != '\0') process_clock();
        p_buff = out_buff;

        if (rinex_version == 2) {
            if (clk_order >= 0) {
                p_buff += sprintf(p_buff, "%-68.68s", line);
                print_clock(clk1.u[clk_order], clk1.l[clk_order], shift_clk);
            } else {
                p_buff += sprintf(p_buff, "%.68s\n", line);
            }
            for (p = &line[68], n = nsat - 12; n > 0; n -= 12, p += 36) {
                p_buff += sprintf(p_buff, "%32.s%.36s\n", " ", p);
            }
        } else {
            if (clk_order >= 0) {
                p_buff += sprintf(p_buff, "%.41s", line);
                print_clock(clk1.u[clk_order], clk1.l[clk_order], shift_clk);
            } else {
                sprintf(p_buff, "%.41s", line);
                CHOP_BLANK(p_buff, p); *p++ = '\n'; p_buff = p;
            }
        }

        data(p_satlst, sattbl, dflag);

        *p_buff = '\0';
        fputs(out_buff, g_out);

        /**** save current epoch ****/
        nsat1 = nsat;
        clk0 = clk1;
        strncpy(sat_lst_old, p_satlst, nsat*3);
        for (i = 0; i < nsat; i++) {
            strncpy(flag1[i], flag[i], ntype_record[i]*2);
            for (j = 0; j < ntype_record[i]; j++) dy0[i][j] = dy1[i][j];
        }
    }
    no_error_exit();
    return CRX_OK;
}

/*---------------------------------------------------------------------*/
static void header(void) {
    char line[MAXCLM], *p;
    if (read_chk_line(line) == 1) error_exit(5, "1.0-2.0");
    crinex_version = atoi(line);
    if ((strncmp(&line[0], "1.0", 3) != 0 && strncmp(&line[0], "3.0", 3) != 0) ||
        !field_is(line, 60, "CRINEX VERS   / TYPE")) error_exit(5, "1.0-2.0");
    if (read_chk_line(line) == 1) error_exit(8, line);

    if (read_chk_line(line) == 1) error_exit(8, line);
    CHOP_BLANK(line, p);
    fprintf(g_out, "%s\n", line);
    if (!field_is(line, 60, "RINEX VERSION / TYPE") ||
        (line[5] != '2' && line[5] != '3' && line[5] != '4')) error_exit(15, "2.x, 3.x  or 4.x");
    rinex_version = atoi(line);

    do {
        read_chk_line(line);
        CHOP_BLANK(line, p);
        fprintf(g_out, "%s\n", line);
        if (field_is(line, 60, "# / TYPES OF OBSERV") && line[5] != ' ') {
            ntype = atoi(line);                                   /* RINEX2 */
        } else if (field_is(line, 60, "SYS / # / OBS TYPES")) {    /* RINEX3 */
            if (line[0] != ' ') ntype_gnss[(unsigned int)line[0]] = atoi(&line[3]);
            if (ntype_gnss[(unsigned int)line[0]] > MAXTYPE) error_exit(16, line);
        }
    } while (!field_is(line, 60, "END OF HEADER"));
}

/*---------------------------------------------------------------------*/
static void read_clock(char *dline, long *yu, long *yl) {
    char *p, *s, *p1;

    p = dline;

    if (*p == '\0') {
        clk_order = -1;
    } else {
        if (*(p+1) == '&') {       /* arc initialization */
            sscanf(p, "%d&", &clk_arc_order);
            if (clk_arc_order > MAX_DIFF_ORDER) error_exit(7, dline);
            clk_order = -1;
            p += 2;
        }
        p1 = p;
        if (*p == '-') p1++;
        s = strchr(p1, '\0');
        if ((s - p1) < 9) {
            *yu = 0;
            *yl = atol(p);
        } else {
            s -= 8;
            *yl = atol(s);
            *s = '\0';
            *yu = atol(p);
            if (*yu < 0) *yl = -*yl;
        }
    }
}

/*---------------------------------------------------------------------*/
static void process_clock(void) {
    int i, j;
    if (clk_order < clk_arc_order) {
        clk_order++;
        for (i = 0, j = 1; i < clk_order; i++, j++) {
            clk1.u[j] = clk1.u[i] + clk0.u[i];
            clk1.l[j] = clk1.l[i] + clk0.l[i];
            clk1.u[j] += clk1.l[j] / 100000000;
            clk1.l[j] %= 100000000;
        }
    } else {
        for (i = 0, j = 1; i < clk_order; i++, j++) {
            clk1.u[j] = clk1.u[i] + clk0.u[j];
            clk1.l[j] = clk1.l[i] + clk0.l[j];
            clk1.u[j] += clk1.l[j] / 100000000;
            clk1.l[j] %= 100000000;
        }
    }
}

/*---------------------------------------------------------------------*/
static int put_event_data(char *dline, char *p_event) {
    int i, n;
    char *p;
    do {
        dline[0] = ep_top_to;
        CHOP_BLANK(dline, p);
        fprintf(g_out, "%s\n", dline);
        if (strlen(dline) > 29) {
            n = atoi(p_event + 1);
            for (i = 0; i < n; i++) {
                read_chk_line(dline);
                CHOP_BLANK(dline, p);
                fprintf(g_out, "%s\n", dline);
                if (field_is(dline, 60, "# / TYPES OF OBSERV") && dline[5] != ' ') {
                    ntype = atoi(dline);
                } else if (field_is(dline, 60, "SYS / # / OBS TYPES")) {
                    if (dline[0] != ' ') ntype_gnss[(unsigned int)dline[0]] = atoi(&dline[3]);
                    if (ntype_gnss[(unsigned int)dline[0]] > MAXTYPE) error_exit(16, dline);
                }
            }
        }

        do {
            nl_count++;
            if (fgets(dline, MAXCLM, g_in) == NULL) stop(exit_status);
        } while (crinex_version >= 3 && dline[0] == '&');
        CHOP_LF(dline, p);

        if (dline[0] != ep_top_from || strlen(dline) < 29 || !isdigit((unsigned char)*p_event)) {
            if (!skip) error_exit(9, dline);
            return 1;
        }
    } while (*p_event != '0' && *p_event != '1');
    return 0;
}

/*---------------------------------------------------------------------*/
static void skip_to_next(char *dline) {
    char *p;
    exit_status = CRX_WARNING;
    if (rinex_version == 2) {
        p = dline + 3;
    } else {
        p = dline + 6;
    }

    do {
        nl_count++;
        if (fgets(dline, MAXCLM, g_in) == NULL) {
            if (rinex_version == 2) {
                fprintf(g_out, "%29d%3d\n%-60sCOMMENT\n", 4, 1, "  *** Some epochs are skipped by CRX2RNX ***");
            } else {
                fprintf(g_out, ">%31d%3d\n%-60sCOMMENT\n", 4, 1, "  *** Some epochs are skipped by CRX2RNX ***");
            }
            stop(exit_status);
        }
    } while (dline[0] != ep_top_from || strlen(dline) < 29 || *p != ' '
             || *(p+3) != ' ' || *(p+6) != ' ' || *(p+9) != ' '
             || *(p+12) != ' ' || *(p+23) != ' ' || *(p+24) != ' '
             || !isdigit((unsigned char)*(p+25)));

    CHOP_LF(dline, p);
    if (rinex_version == 2) {
        fprintf(g_out, "%29d%3d\n%-60sCOMMENT\n", 4, 1, "  *** Some epochs are skipped by CRX2RNX ***");
    } else {
        fprintf(g_out, ">%31d%3d\n%-60sCOMMENT\n", 4, 1, "  *** Some epochs are skipped by CRX2RNX ***");
    }
}

/*---------------------------------------------------------------------*/
static void set_sat_table(char *p_new, char *p_old, int nsat1, int *sattbl) {
    int i, j;
    char *ps;

    if (rinex_version == 2) {
        for (i = 0; i < nsat; i++) ntype_record[i] = ntype;
    } else {
        for (i = 0, ps = p_new; i < nsat; i++, ps += 3) {
            ntype_record[i] = ntype_gnss[(unsigned int)*ps];
            if (ntype_record[i] < 0) error_exit(20, p_new);
        }
    }
    for (i = 0; i < nsat; i++, p_new += 3) {
        *sattbl = -1;
        for (j = 0, ps = p_old; j < nsat1; j++, ps += 3) {
            if (strncmp(p_new, ps, 3) == 0) {
                *sattbl = j;
                break;
            }
        }
        sattbl++;
    }
}

/*---------------------------------------------------------------------*/
static void data(char *p_sat_lst, int *sattbl, char dflag[][MAXTYPE*2]) {
    data_format *py1, *py0;
    int i, j, k, k1, *i0;
    char *p;

    for (i = 0, i0 = sattbl, p = p_sat_lst; i < nsat; i++, i0++, p += 3) {
        if (rinex_version >= 3) {
            ntype = ntype_record[i];
            strncpy(p_buff, p, 3);
            p_buff += 3;
        }
        if (*i0 < 0) {
            if (rinex_version >= 3) {
                *flag[i] = '\0';
            } else {
                sprintf(flag[i], "%-*s", ntype*2, dflag[i]);
            }
        } else {
            strncpy(flag[i], flag1[*i0], ntype*2);
        }
        repair(flag[i], dflag[i]);

        for (j = 0, py1 = dy1[i]; j < ntype; j++, py1++) {
            if (py1->arc_order >= 0) {
                py0 = &(dy0[*i0][j]);
                if (py1->order < py1->arc_order) {
                    (py1->order)++;
                    for (k = 0, k1 = 1; k < py1->order; k++, k1++) {
                        py1->u[k1] = py1->u[k] + py0->u[k];
                        py1->l[k1] = py1->l[k] + py0->l[k];
                        py1->u[k1] += py1->l[k1] / 100000;
                        py1->l[k1] %= 100000;
                    }
                } else {
                    for (k = 0, k1 = 1; k < py1->order; k++, k1++) {
                        py1->u[k1] = py1->u[k] + py0->u[k1];
                        py1->l[k1] = py1->l[k] + py0->l[k1];
                        py1->u[k1] += py1->l[k1] / 100000;
                        py1->l[k1] %= 100000;
                    }
                }
                putfield(py1, &flag[i][j*2]);
            } else {
                if (crinex_version == 1) {
                    p_buff += sprintf(p_buff, "                ");
                    flag[i][j*2] = flag[i][j*2+1] = ' ';
                } else {
                    p_buff += sprintf(p_buff, "              %c%c", flag[i][j*2], flag[i][j*2+1]);
                }
            }
            if ((j + 1) == ntype || (rinex_version == 2 && (j + 1) % 5 == 0)) {
                while (*--p_buff == ' ') {}
                p_buff++;
                *p_buff++ = '\n';
            }
        }
    }
}

/*---------------------------------------------------------------------*/
static void repair(char *s, char *ds) {
    for (; *s != '\0' && *ds != '\0'; ds++, s++) {
        if (*ds == ' ') continue;
        if (*ds == '&')
            *s = ' ';
        else
            *s = *ds;
    }
    if (*ds != '\0') {
        sprintf(s, "%s", ds);
        for (; *s != '\0'; s++) {
            if (*s == '&') *s = ' ';
        }
    }
}

/*---------------------------------------------------------------------*/
static int getdiff(data_format *y, data_format *dy0, int i0, char *dflag) {
    int j, length;
    char *s, *s1, *s2, line[MAXCLM];

    if (read_chk_line(line) != 0) return 1;
    for (j = 0, s = line; j < ntype; s++) {
        if (*s == '\0') {
            j++;
            *(s+1) = '\0';
        } else if (*s == ' ') {
            j++;
            *s = '\0';
        }
    }
    strcpy(dflag, s);

    s1 = line;
    for (j = 0; j < ntype; j++, y++, dy0++) {
        if (*s1 == '\0') {
            y->arc_order = -1;
            y->order = -1;
            s1++;
        } else {
            if (*(s1+1) == '&') {
                y->order = -1;
                y->arc_order = atoi(s1);
                s1 += 2;
                if (y->arc_order > MAX_DIFF_ORDER) error_exit(7, line);
            } else if (i0 < 0) {
                if (!skip) error_exit(11, line);
                return 1;
            } else if (dy0->arc_order < 0) {
                if (!skip) error_exit(12, line);
                return 1;
            } else {
                y->order = dy0->order;
                y->arc_order = dy0->arc_order;
            }
            length = (s2 = strchr(s1, '\0')) - s1;
            if (*s1 == '-') length--;
            if (length < 6) {
                y->u[0] = 0;
                y->l[0] = atol(s1);
            } else {
                s = s2 - 5;
                y->l[0] = atol(s);
                *s = '\0';
                y->u[0] = atol(s1);
                if (y->u[0] < 0) y->l[0] = -y->l[0];
            }
            s1 = s2 + 1;
        }
    }
    return 0;
}

/*---------------------------------------------------------------------*/
static void putfield(data_format *y, char *flag) {
    int i;

    i = y->order;

    if (y->u[i] < 0 && y->l[i] > 0) {
        y->u[i]++; y->l[i] -= 100000;
    } else if (y->u[i] > 0 && y->l[i] < 0) {
        y->u[i]--; y->l[i] += 100000;
    }

    if (y->u[i] != 0) {
        p_buff += sprintf(p_buff, "%8ld %5.5ld%c%c", y->u[i], labs(y->l[i]), *flag, *(flag+1));
        p_buff[-8] = p_buff[-7];
        p_buff[-7] = p_buff[-6];
        if (y->u[i] > 99999999 || y->u[i] < -9999999) {
            if (output_overflow) {
                exit_status = CRX_WARNING;
            } else {
                error_exit(17, "Data record");
            }
        }
    } else {
        p_buff += sprintf(p_buff, "         %5.5ld%c%c", labs(y->l[i]), *flag, *(flag+1));
        if (p_buff[-7] != '0') {
            p_buff[-8] = p_buff[-7];
            p_buff[-7] = p_buff[-6];
            if (y->l[i] < 0) p_buff[-9] = '-';
        } else if (p_buff[-6] != '0') {
            p_buff[-7] = p_buff[-6];
            p_buff[-8] = (y->l[i] < 0) ? '-' : ' ';
        } else {
            p_buff[-7] = (y->l[i] < 0) ? '-' : ' ';
        }
    }
    p_buff[-6] = '.';
}

/*---------------------------------------------------------------------*/
static void print_clock(long yu, long yl, int shift_clk) {
    char tmp[8], *p_tmp, *p;
    int n, sgn;

    if (yu < 0 && yl > 0) {
        yu++; yl -= 100000000;
    } else if (yu > 0 && yl < 0) {
        yu--; yl += 100000000;
    }

    sgn = (yl < 0) ? -1 : 1;
    n = sprintf(tmp, "%.*ld", shift_clk+1, yu*10+sgn);
    n--;
    p_tmp = &tmp[n];
    *p_tmp = '\0';
    p_tmp -= shift_clk;
    p_buff += sprintf(p_buff, "  .%s", p_tmp);
    if (n > shift_clk) {
        p_tmp--;
        p = p_buff - shift_clk - 2;
        *p = *p_tmp;

        if (n > shift_clk+1) {
            *(p-1) = *(p_tmp-1);
            if (n > shift_clk+2) {
                if (output_overflow) {
                    exit_status = CRX_WARNING;
                } else {
                    error_exit(17, "Clock offset");
                }
            }
        }
    }

    p_buff += sprintf(p_buff, "%8.8ld\n", labs(yl));
}

/*---------------------------------------------------------------------*/
static int read_chk_line(char *line) {
    char *p;

    nl_count++;
    if (fgets(line, MAXCLM, g_in) == NULL) error_exit(8, line);
    if ((p = strchr(line, '\n')) == NULL) {
        if (fgetc(g_in) == EOF) {
            error_exit(8, line);
        } else {
            if (!skip) error_exit(13, line);
            return 1;
        }
    }
    if (*(p-1) == '\n') p--;
    if (*(p-1) == '\r') p--;
    *p = '\0';
    return 0;
}

/*---------------------------------------------------------------------*/
static void error_exit(int error_no, const char *string) {
    if (g_err != NULL && g_errLen > 0) {
        snprintf(g_err, g_errLen, "CRINEX decode error %d at line %ld (%s)",
                 error_no, nl_count, string ? string : "");
    }
    stop(CRX_ERROR);
}

/*---------------------------------------------------------------------*/
static void no_error_exit(void) {
    stop(exit_status);
}
