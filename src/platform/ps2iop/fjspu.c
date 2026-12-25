/*
 * The I/O processor's side of the music on the sound chip (wave_ps2.c): libsd's calls, taken over RPC.
 * (ps2sdk's sdrdrv.irx would do, but it asks for a newer libsd than the one there is to load.)
 */

#include "irx_imports.h"
#include "fjspu.h"

IRX_ID("fjspu", 1, 0);

static SifRpcDataQueue_t queue;
static SifRpcServerData_t server;
static unsigned int buffer[FJSPU_WRITES * 2];
static int reply[4];

static void *serve(int function, void *data, int size)
{
    const unsigned int *args = data;
    reply[0] = 0;
    switch (function) {
    case FJSPU_BATCH: {
        const fjspu_write *w = data;
        for (int i = 0; i < size / (int)sizeof *w; i++) {
            if (w[i].what == FJSPU_PARAM)
                sceSdSetParam(w[i].entry, (u16)w[i].value);
            else if (w[i].what == FJSPU_SWITCH)
                sceSdSetSwitch(w[i].entry, w[i].value);
            else
                sceSdSetAddr(w[i].entry, w[i].value);
        }
        break;
    }
    case FJSPU_UPLOAD:
        reply[0] = sceSdVoiceTrans(0, SD_TRANS_WRITE | SD_TRANS_MODE_DMA, (u8 *)args[0], (u32 *)args[1], args[2]);
        if (reply[0] >= 0)
            sceSdVoiceTransStatus(0, 1);
        break;
    case FJSPU_READ:
        reply[0] = args[0] == FJSPU_ADDR ? (int)sceSdGetAddr((u16)args[1]) : sceSdGetParam((u16)args[1]);
        break;
    }
    return reply;
}

static void loop(void *arg)
{
    (void)arg;
    sceSifInitRpc(0);
    sceSifSetRpcQueue(&queue, GetThreadId());
    sceSifRegisterRpc(&server, FJSPU_SERVER, serve, buffer, NULL, NULL, &queue);
    sceSifRpcLoop(&queue);
}

int _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    iop_thread_t t = { .attr = TH_C, .thread = loop, .priority = 40, .stacksize = 0x1000 };
    const int id = CreateThread(&t);
    if (id < 0 || StartThread(id, NULL) < 0)
        return MODULE_NO_RESIDENT_END;
    return MODULE_RESIDENT_END;
}
