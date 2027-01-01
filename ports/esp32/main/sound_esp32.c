/* Sound on I2S. */
#include "pins.h"

#include "driver/i2s_std.h"

static i2s_chan_handle_t output;
static HalSound now;

static void sound_close(void)
{
    if (!output) return;
    i2s_channel_disable(output);
    i2s_del_channel(output);
    output = NULL;
}

void sound_release(uint32_t pin)
{
    if (output && (now.clock == pin || now.frame == pin || now.data == pin)) sound_close();
}

/* A quarter of a second at 16 kHz, in 8 KB of the memory inside the chip. */
#define PARTS 8
#define FRAMES 512

const char *hal_sound(const HalSound *s)
{
    sound_close();
    if (!s->rate) return NULL;
    if (!pin_usable(s->clock) || !pin_usable(s->frame) || !pin_usable(s->data) || s->clock == s->frame || s->clock == s->data || s->frame == s->data)
        return "these pins cannot be used for sound";
    pin_release(s->clock);
    pin_release(s->frame);
    pin_release(s->data);
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    channel.dma_desc_num = PARTS;
    channel.dma_frame_num = FRAMES;
    channel.auto_clear_after_cb = true; /* silence when nothing follows */
    if (i2s_new_channel(&channel, &output, NULL) != ESP_OK) {
        output = NULL;
        return "there is not enough memory for sound";
    }
    i2s_std_config_t cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(s->rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = s->clock, .ws = s->frame, .dout = s->data, .din = I2S_GPIO_UNUSED},
    };
    /* A chip without a clock of its own, such as the PCM5101, needs 1 MHz or more here. */
    cfg.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;
    cfg.slot_cfg.ws_width = 32;
    cfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
    if (i2s_channel_init_std_mode(output, &cfg) != ESP_OK || i2s_channel_enable(output) != ESP_OK) {
        i2s_del_channel(output);
        output = NULL;
        return "this chip cannot do this sample rate";
    }
    now = *s;
    return NULL;
}

size_t hal_sound_write(const uint8_t *samples, size_t n)
{
    size_t taken = 0;
    if (output) i2s_channel_write(output, samples, n, &taken, 0);
    return taken;
}
