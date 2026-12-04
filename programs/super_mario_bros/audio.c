/* SMB uses the two pulse channels, triangle, noise and the DAC level.
   Clock their envelopes and counters at NTSC rates and emit mono PCM. */

enum { AUDIO_RATE = 48000, CPU_RATE = 1789773 };
#include "mixer.inc"

static const uint8_t lengths[32] = {
    10,254,20,2,40,4,80,6,160,8,60,10,14,12,26,14,
    12,16,24,18,48,20,96,22,192,24,72,26,16,28,32,30
};
static const uint16_t noise_periods[16] = {
    4,8,16,32,64,96,128,160,202,254,380,508,762,1016,2034,4068
};
static const uint8_t duty_bits[4] = {0x02, 0x06, 0x1e, 0xf9};

static struct Channel {
    unsigned period, length, phase, counter;
    unsigned envelope, envelope_div, envelope_reload;
    unsigned sweep_div, sweep_reload;
} channels[4];
static uint8_t audio_regs[24];
static unsigned noise_shift = 1, linear, linear_reload, quarter, quarter_phase, sample_phase;
static int dc_estimate;

static void apu_write(unsigned reg, uint8_t value) {
    audio_regs[reg] = value;
    if (reg < 16) {
        unsigned index = reg >> 2;
        struct Channel *ch = channels + index;
        switch (reg & 3) {
        case 1: ch->sweep_reload = 1; break;
        case 2: ch->period = (ch->period & 0x700) | value; break;
        case 3:
            ch->period = (ch->period & 255) | ((value & 7) << 8);
            if (audio_regs[0x15] & (1u << index)) ch->length = lengths[value >> 3];
            ch->envelope_reload = 1;
            if (index < 2) ch->phase = 0;
            if (index == 2) linear_reload = 1;
            break;
        }
    } else if (reg == 0x15) {
        for (unsigned i = 0; i < 4; ++i)
            if (!(value & (1u << i))) channels[i].length = 0;
    } else if (reg == 0x17) {
        quarter = quarter_phase = 0;
    }
}

static int sweep_target(unsigned channel, unsigned period) {
    unsigned sweep = audio_regs[4 * channel + 1];
    int delta = period >> (sweep & 7);
    return (int)period + ((sweep & 8) ? -delta - (channel == 0) : delta);
}

static void apu_quarter_tick(void) {
    unsigned five_step = audio_regs[0x17] >> 7;
    unsigned half = quarter == 1 || quarter == (five_step ? 4u : 3u);
    if (!five_step || quarter != 3) {
        for (unsigned i = 0; i < 4; ++i) {
            struct Channel *ch = channels + i;
            unsigned settings = audio_regs[4 * i];
            if (i == 2) {
                if (linear_reload) linear = settings & 127;
                else if (linear) --linear;
                if (!(settings & 128)) linear_reload = 0;
            } else if (ch->envelope_reload) {
                ch->envelope_reload = 0;
                ch->envelope = 15;
                ch->envelope_div = settings & 15;
            } else if (ch->envelope_div) {
                --ch->envelope_div;
            } else {
                ch->envelope_div = settings & 15;
                if (ch->envelope) --ch->envelope;
                else if (settings & 32) ch->envelope = 15;
            }
            if (!half) continue;
            if (!(settings & (i == 2 ? 128 : 32)) && ch->length) --ch->length;
            if (i >= 2) continue;
            unsigned sweep = audio_regs[4 * i + 1];
            int target = sweep_target(i, ch->period);
            if (!ch->sweep_div && (sweep & 128) && (sweep & 7) &&
                ch->period >= 8 && target >= 0 && target <= 0x7ff) ch->period = target;
            if (!ch->sweep_div || ch->sweep_reload) {
                ch->sweep_reload = 0;
                ch->sweep_div = (sweep >> 4) & 7;
            } else --ch->sweep_div;
        }
    }
    if (++quarter == 4 + five_step) quarter = 0;
}

static unsigned volume(unsigned i) {
    unsigned settings = audio_regs[4 * i];
    return settings & 16 ? settings & 15 : channels[i].envelope;
}

static void audio_render(int16_t *samples, unsigned count) {
    while (count--) {
        if ((quarter_phase += 240) >= AUDIO_RATE) {
            quarter_phase -= AUDIO_RATE;
            apu_quarter_tick();
        }
        sample_phase += CPU_RATE;
        unsigned cycles = sample_phase / AUDIO_RATE;
        sample_phase -= cycles * AUDIO_RATE;
        unsigned pulse = 0;
        for (unsigned i = 0; i < 2; ++i) {
            struct Channel *ch = channels + i;
            unsigned timer = 2 * (ch->period + 1);
            ch->counter += cycles;
            while (ch->counter >= timer) {
                ch->counter -= timer;
                ch->phase = (ch->phase + 1) & 7;
            }
            if (ch->length && ch->period >= 8 && sweep_target(i, ch->period) <= 0x7ff &&
                (duty_bits[audio_regs[4 * i] >> 6] & (1u << ch->phase))) pulse += volume(i);
        }
        struct Channel *triangle = channels + 2;
        if (triangle->length && linear && triangle->period >= 2) {
            triangle->counter += cycles;
            while (triangle->counter > triangle->period) {
                triangle->counter -= triangle->period + 1;
                triangle->phase = (triangle->phase + 1) & 31;
            }
        }
        unsigned tri = triangle->phase < 16 ? 15 - triangle->phase : triangle->phase - 16;
        struct Channel *noise = channels + 3;
        unsigned timer = noise_periods[audio_regs[14] & 15];
        unsigned tap = audio_regs[14] & 128 ? 6 : 1;
        noise->counter += cycles;
        while (noise->counter >= timer) {
            noise->counter -= timer;
            noise_shift = (noise_shift >> 1) | (((noise_shift ^ (noise_shift >> tap)) & 1) << 14);
        }
        unsigned random = (noise->length && !(noise_shift & 1)) ? volume(3) : 0;
        // Integer approximation of the NES pulse and TND mixer curves.
        unsigned tnd = 3 * tri + 2 * random + (audio_regs[17] & 127);
        int value = pulse_mix[pulse] + tnd_mix[tnd];
        dc_estimate += ((value << 8) - dc_estimate) >> 8;
        *samples++ = value - (dc_estimate >> 8);
    }
}
