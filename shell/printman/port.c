/**
 * @file port.c
 * @brief w16 Print Manager: where a queue's data goes. "LPTn" and "COMn"
 * are the communications driver's ports, a COM port set as WIN.INI's
 * [ports] says ("COM1:=9600,n,8,1,x"); anything else is a file made anew
 * (a device's name with an extension, "LPT1.DOS", is DOS's own).
 */
#include "printman.h"

/** @brief Is this a port of COMM.DRV's? */
static BOOL is_comm(const char *port)
{
    char s[4];
    int n = lstrlen(port);
    lstrcpyn(s, port, 4);
    return n == 4 && port[3] >= '1' && port[3] <= '9' && (!lstrcmpi(s, "LPT") || !lstrcmpi(s, "COM"));
}

/** @brief Sets a COM port up from WIN.INI [ports]. */
static void set_comm(int id, const char *port)
{
    char key[8], line[64], def[72];
    DCB dcb;
    int i, commas = 0;
    wsprintf(key, "%s:", (LPSTR)port);
    if (!GetProfileString("ports", key, "9600,n,8,1", line, sizeof line))
        lstrcpy(line, "9600,n,8,1");
    for (i = 0; line[i]; i++)           /* the fifth field: x or p */
        if (line[i] == ',' && ++commas == 4) {
            line[i++] = 0;
            break;
        }
    wsprintf(def, "%s:%s", (LPSTR)port, (LPSTR)line);
    if (BuildCommDCB(def, &dcb))
        return;
    dcb.Id = (BYTE)id;
    if (commas >= 4 && (line[i] == 'x' || line[i] == 'X')) {
        dcb.fOutX = 1;
        dcb.XonChar = 0x11;
        dcb.XoffChar = 0x13;
        dcb.XonLim = dcb.XoffLim = 100;
    } else if (commas >= 4 && (line[i] == 'p' || line[i] == 'P')) {
        dcb.fOutxCtsFlow = 1;
        dcb.CtsTimeout = 0xFFFF;
    }
    SetCommState(&dcb);
}

/** @brief Opens the queue's output. @return FALSE when it cannot be */
BOOL port_open(QUEUE *q)
{
    q->comm = is_comm(q->port);
    q->some = FALSE;
    q->since = GetTickCount();
    if (q->comm) {
        q->out = OpenComm(q->port, 16, 4096);
        if (q->out < 0) {
            q->out = -1;
            return FALSE;
        }
        if (q->port[0] == 'C' || q->port[0] == 'c')
            set_comm(q->out, q->port);
        return TRUE;
    }
    q->out = _lcreat(q->port, 0);
    return q->out != HFILE_ERROR;
}

/**
 * @brief Writes to the output.
 * @param q       the queue
 * @param p       the bytes
 * @param n       how many
 * @param trouble gets the string of what is wrong when nothing has gone for
 *                the port's time (WIN.INI's Device Not Selected and
 *                Transmission Retry), else 0
 * @return how many it took (0: try again)
 */
int port_write(QUEUE *q, const BYTE *p, int n, int *trouble)
{
    COMSTAT cs;
    int e, w;
    DWORD limit;
    *trouble = 0;
    if (!q->comm) {
        w = _lwrite(q->out, (LPCSTR)p, n);
        if (w != n)
            *trouble = IDS_NOWRITE;
        return w == n ? n : 0;
    }
    e = GetCommError(q->out, &cs);
    w = 4096 - (int)cs.cbOutQue;
    if (w > n)
        w = n;
    if (w > 0) {
        w = WriteComm(q->out, (LPCSTR)p, w);
        if (w < 0)
            w = -w;
        e |= GetCommError(q->out, &cs);
        if (e & (CE_DNS | CE_OOP | CE_IOE | CE_PTO) && !w)
            w = 0;
    } else
        w = 0;
    if (w > 0) {
        q->some = TRUE;
        q->since = GetTickCount();
        return w;
    }
    limit = GetSpoolJob(q->some ? 32 : 33, (LONG)(q - queues));
    if (GetTickCount() - q->since >= limit) {
        *trouble = e & CE_OOP ? IDS_NOPAPER : q->some && !(e & CE_DNS) ? IDS_TIMEOUT : IDS_OFFLINE;
        q->since = GetTickCount();
    }
    return 0;
}

/** @brief Has everything gone from the port's queue? */
BOOL port_empty(QUEUE *q)
{
    COMSTAT cs;
    if (!q->comm || q->out < 0)
        return TRUE;
    GetCommError(q->out, &cs);
    return cs.cbOutQue == 0;
}

/** @brief Closes the output. @param flush FALSE: what waits is thrown away */
void port_close(QUEUE *q, BOOL flush)
{
    if (q->out >= 0) {
        if (q->comm) {
            if (!flush)
                FlushComm(q->out, 0);
            CloseComm(q->out);
        } else
            _lclose(q->out);
    }
    q->out = -1;
}
