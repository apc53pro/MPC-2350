/* The APU renderer fills a ring of 48 kHz mono PCM ahead of one looping voice
   of our own voice table (audio interface 2.0): the firmware mixer reads the
   ring in place, so there are no handoffs between buffers. The game's frame
   period is nudged to keep the lead between AUDIO_REFILL_LOW and _HIGH. */

enum {
    AUDIO_RING = 8192, AUDIO_PREROLL = 2400,
    AUDIO_REFILL_LOW = 1900, AUDIO_REFILL_HIGH = 4500
};

static int16_t pcm[AUDIO_RING];
static volatile NarmAudioVoice audio_voice;
static uint32_t audio_written, audio_read, audio_last_position, audio_poll_at;
static int audio_registered;
static unsigned audio_playing;

static void pcm_produce(unsigned samples) {
    while (samples) {
        unsigned offset = audio_written % AUDIO_RING;
        unsigned n = AUDIO_RING - offset;
        if (n > samples) n = samples;
        audio_render(pcm + offset, n);
        audio_written += n;
        samples -= n;
    }
}

static void pcm_service(uint32_t now) {
    if ((int32_t)(now - audio_poll_at) < 0) return;
    audio_poll_at = now + 2000;
    if (!audio_registered) {
        if ((ctx->audio->status(ctx) & 3) != 3) return;
        if (ctx->audio->voices(ctx, &audio_voice, 1) < 0) return;
        audio_registered = 1;
    }
    if (!audio_playing) {
        if (audio_written < AUDIO_PREROLL) return;
        // Start (or restart after a stall) with the newest AUDIO_PREROLL samples.
        uint32_t first = audio_written - AUDIO_PREROLL;
        audio_voice.samples = pcm;
        audio_voice.frames = AUDIO_RING;
        audio_voice.channels = 1;
        audio_voice.loop_start = 0;
        audio_voice.loop_end = AUDIO_RING;
        audio_voice.rate = 1.0f;
        audio_voice.gain_left = 1.0f;
        audio_voice.gain_right = 1.0f;
        audio_voice.start_frame = first % AUDIO_RING;
        audio_voice.start = audio_voice.start + 1;
        audio_read = first;
        audio_last_position = first % AUDIO_RING;
        audio_playing = 1;
        return;
    }
    if (audio_voice.seen_start != audio_voice.start) return;   // not applied yet
    uint32_t position = audio_voice.position;
    audio_read += (position + AUDIO_RING - audio_last_position) % AUDIO_RING;
    audio_last_position = position;
    if ((int32_t)(audio_written - audio_read) < 128) {
        // A long stall exhausted the lead: mute, then restart once refilled.
        audio_voice.gain_left = 0.0f;
        audio_voice.gain_right = 0.0f;
        audio_playing = 0;
    }
}

static unsigned pcm_frame_period(unsigned nominal) {
    if (!audio_playing) return nominal;
    int lead = (int32_t)(audio_written - audio_read);
    if (lead < AUDIO_REFILL_LOW) return nominal - 500;
    if (lead > AUDIO_REFILL_HIGH) return nominal + 500;
    return nominal;
}
