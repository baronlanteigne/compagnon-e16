/*
 * midiprobe: is Compagnon answering, below the browser? Lists the WinMM MIDI
 * ports, opens the ones named like the argument (default "E16"), sends
 * HELLO and STATE_REQ, and prints every message that comes back for 2 s.
 *
 *   clang -O1 midiprobe.c -o midiprobe.exe -lwinmm
 *   midiprobe [name-part]
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <string.h>

static volatile LONG got, stopping;
static MIDIHDR inhdr[4];
static char inbuf[4][512];

static void dump(const char *what, const unsigned char *p, DWORD n)
{
    if (n > 5 && p[0] == 0xF0 && p[1] == 0x7D && p[2] == 0x45 && p[3] == 0x60) { /* the launcher's log */
        printf("%8lu ms  log: %.*s\n", GetTickCount() % 100000, (int)(n - 5), (const char *)p + 4);
        return;
    }
    printf("%8lu ms  %s %2lu B:", GetTickCount() % 100000, what, n);
    for (DWORD i = 0; i < n; i++)
        printf(" %02X", p[i]);
    putchar('\n');
}

static void CALLBACK on_in(HMIDIIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    (void)inst;
    (void)p2;
    if (msg == MIM_DATA) {
        DWORD m = (DWORD)p1;
        unsigned char b[3] = {(unsigned char)m, (unsigned char)(m >> 8), (unsigned char)(m >> 16)};
        if (b[0] != 0xF8 && b[0] != 0xFE) /* skip clock / active sensing */
            dump("in  short", b, 3);
        InterlockedIncrement(&got);
    } else if (msg == MIM_LONGDATA) {
        MIDIHDR *hd = (MIDIHDR *)p1;
        if (hd->dwBytesRecorded) {
            dump("in  sysex", (unsigned char *)hd->lpData, hd->dwBytesRecorded);
            InterlockedIncrement(&got);
        }
        if (!stopping)
            midiInAddBuffer(h, hd, sizeof *hd); /* not strictly allowed in a callback; fine for a probe */
    } else if (msg == MIM_LONGERROR || msg == MIM_ERROR) {
        printf("in  error %u\n", msg);
    }
}

static int send_sysex(HMIDIOUT out, const unsigned char *m, DWORD n)
{
    MIDIHDR hd;
    memset(&hd, 0, sizeof hd);
    hd.lpData = (LPSTR)m;
    hd.dwBufferLength = n;
    if (midiOutPrepareHeader(out, &hd, sizeof hd) != MMSYSERR_NOERROR)
        return -1;
    MMRESULT r = midiOutLongMsg(out, &hd, sizeof hd);
    for (int i = 0; i < 200 && !(hd.dwFlags & MHDR_DONE); i++)
        Sleep(5);
    midiOutUnprepareHeader(out, &hd, sizeof hd);
    dump(r == MMSYSERR_NOERROR ? "out sysex" : "out FAIL ", m, n);
    return r == MMSYSERR_NOERROR ? 0 : (int)r;
}

static DWORD WINAPI watchdog(LPVOID arg)
{
    (void)arg;
    Sleep(12000);
    printf("watchdog: stuck, quitting\n");
    ExitProcess(3);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    CreateThread(NULL, 0, watchdog, NULL, 0, NULL);
    const char *want = argc > 1 ? argv[1] : "E16";
    int in_id = -1, out_id = -1;
    UINT ni = midiInGetNumDevs(), no = midiOutGetNumDevs();
    printf("inputs:\n");
    for (UINT i = 0; i < ni; i++) {
        MIDIINCAPSA c;
        if (midiInGetDevCapsA(i, &c, sizeof c) == MMSYSERR_NOERROR) {
            printf("  %u: %s\n", i, c.szPname);
            if (in_id < 0 && strstr(c.szPname, want))
                in_id = (int)i;
        }
    }
    printf("outputs:\n");
    for (UINT i = 0; i < no; i++) {
        MIDIOUTCAPSA c;
        if (midiOutGetDevCapsA(i, &c, sizeof c) == MMSYSERR_NOERROR) {
            printf("  %u: %s\n", i, c.szPname);
            if (out_id < 0 && strstr(c.szPname, want))
                out_id = (int)i;
        }
    }
    if (in_id < 0 || out_id < 0) {
        printf("no port with \"%s\" in its name\n", want);
        return 1;
    }
    HMIDIIN in;
    HMIDIOUT out;
    MMRESULT r = midiInOpen(&in, (UINT)in_id, (DWORD_PTR)on_in, 0, CALLBACK_FUNCTION);
    if (r != MMSYSERR_NOERROR) {
        printf("can't open input %d: error %u (%s)\n", in_id, r, r == MMSYSERR_ALLOCATED ? "in use by another program" : "?");
        return 1;
    }
    for (int i = 0; i < 4; i++) {
        inhdr[i].lpData = inbuf[i];
        inhdr[i].dwBufferLength = sizeof inbuf[i];
        midiInPrepareHeader(in, &inhdr[i], sizeof inhdr[i]);
        midiInAddBuffer(in, &inhdr[i], sizeof inhdr[i]);
    }
    midiInStart(in);
    r = midiOutOpen(&out, (UINT)out_id, 0, 0, CALLBACK_NULL);
    if (r != MMSYSERR_NOERROR) {
        printf("can't open output %d: error %u (%s)\n", out_id, r, r == MMSYSERR_ALLOCATED ? "in use by another program" : "?");
        return 1;
    }
    printf("opened in %d, out %d\n", in_id, out_id);
    static const unsigned char hello[] = {0xF0, 0x7D, 0x45, 0x31, 0x40, 0xF7};
    static const unsigned char state[] = {0xF0, 0x7D, 0x45, 0x31, 0x7E, 0xF7};
    static const unsigned char page2[] = {0xF0, 0x7D, 0x45, 0x31, 0x21, 0x01, 0xF7};
    static const unsigned char logreq[] = {0xF0, 0x7D, 0x45, 0x61, 0xF7};
    if (argc > 2 && strcmp(argv[2], "log") == 0) {
        send_sysex(out, logreq, sizeof logreq); /* the launcher resends its log */
        Sleep(1500);
    }
    send_sysex(out, hello, sizeof hello);
    Sleep(400);
    send_sysex(out, state, sizeof state);
    Sleep(400);
    if (argc > 2 && strcmp(argv[2], "page") == 0) {
        send_sysex(out, page2, sizeof page2);
        Sleep(400);
    }
    Sleep(1200);
    printf("%ld messages in\n", got);
    stopping = 1;
    midiInStop(in);
    midiInReset(in);
    for (int i = 0; i < 4; i++)
        midiInUnprepareHeader(in, &inhdr[i], sizeof inhdr[i]);
    midiInClose(in);
    midiOutClose(out);
    return 0;
}
