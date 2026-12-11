#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "hal_adv.h"
#include "dos_runtime.h"

extern unsigned char vidmode;
extern unsigned char gb_video_cga[16384];
extern unsigned short int segregs[4];

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <img_path> <max_steps> <out_ppm>\n", argv[0]);
        return 1;
    }
    const char *img = argv[1];
    uint32_t max_steps = (uint32_t)strtoul(argv[2], NULL, 10);
    const char *out_ppm = argv[3];

    hal_adv_init();
    int64_t insns = rt_dos_run(img, max_steps);
    printf("[WIN_TEST] img=%s steps=%u insns=%lld vidmode=%u CS=%04X\n",
           img, max_steps, (long long)insns, (unsigned)vidmode,
           (unsigned)segregs[1]);
    if (vidmode < 4) {
        for (int r = 0; r < 25; r++) {
            char line[81];
            int nonspace = 0;
            for (int c = 0; c < 80; c++) {
                unsigned char ch = gb_video_cga[(r * 80 + c) * 2];
                if (ch >= 32 && ch < 127) { line[c] = (char)ch; if (ch != ' ') nonspace = 1; }
                else line[c] = ' ';
            }
            line[80] = 0;
            if (nonspace) printf("  ROW %02d: %s\n", r, line);
        }
    }
    hal_sim_save_png(out_ppm, NULL);
    return (insns > 0) ? 0 : 1;
}
