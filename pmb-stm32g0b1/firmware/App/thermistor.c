#include "thermistor.h"
#include "board.h"
#include <math.h>

int16_t thermistor_raw_to_cc(uint16_t raw)
{
    /* Guard the divider endpoints */
    if (raw < 8 || raw > (ADC_FULLSCALE - 8)) return THERM_INVALID_CC;

    /* Rntc on top, 4.7k on bottom: Rntc = Rbot * (FS - raw) / raw. */
    float rntc = (float)THERM_PULLDOWN_OHM * (float)(ADC_FULLSCALE - raw) / (float)raw;
    if (rntc < 1.0f) return THERM_INVALID_CC;

    float lnr = logf(rntc);
    float inv_t = THERM_SH_A + THERM_SH_B * lnr + THERM_SH_C * lnr * lnr * lnr;
    if (inv_t <= 0.0f) return THERM_INVALID_CC;

    float temp_c = (1.0f / inv_t) - 273.15f;
    if (temp_c < -45.0f || temp_c > 160.0f) return THERM_INVALID_CC;
    return (int16_t)lrintf(temp_c * 100.0f);
}
