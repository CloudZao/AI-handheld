/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "drivers/audio/md_audio.h"

#include <rtthread.h>
#include <rtdevice.h>
#include <aic_osal.h>

/* D126 AI HandHeld V1.0: U8 drives both mono amplifiers. The SDK switches
 * U9 on PD24. U5 on PD10 has its own enable. PD6 is a volume button. */
#define ES8311_ADDR     0x18
#define DAC_INPUT       0x09
#define DAC_VOLUME      0x32
#define INPUT_HZ        24000u
#define GAME_SAMPLES    (INPUT_HZ / 60)
#define OUTPUT_HZ       (INPUT_HZ * 2)
#define PERIOD_BYTES    RT_AUDIO_REPLAY_MP_BLOCK_SIZE

static int16_t pcm[GAME_SAMPLES * 2 * 2];
static rt_device_t speaker;
static rt_base_t spk1, spk2;
static unsigned int gain, target_gain;
static int last;
static unsigned int queue_full, short_writes;

_Static_assert(sizeof(pcm) == 2 * PERIOD_BYTES, "md345 requires 1600-byte audio periods");
_Static_assert(RT_AUDIO_REPLAY_MP_BLOCK_COUNT >= 2, "audio frame must fit replay pool");

/* DMA may drain the last block between the SDK's empty and index checks. */
static unsigned queued_blocks(struct rt_audio_replay *replay)
{
    rt_base_t level = rt_hw_interrupt_disable();
    unsigned count = rt_data_queue_len(&replay->queue);
    rt_hw_interrupt_enable(level);
    return count;
}

static int open_output(unsigned int sample_rate,bool first,bool second);
static bool use_spk1=true, use_spk2=true;

static void amplifiers(int level)
{
    rt_pin_write(spk1, use_spk1 ? level : PIN_LOW);
    rt_pin_write(spk2, use_spk2 ? level : PIN_LOW);
}

/* Pause discards pending audio. The SDK's normal close waits forever for
 * an empty-queue DMA interrupt, including when DMA never started. Switching
 * to direct mode for stop only bypasses that wait while still stopping
 * I2S and releasing the DMA channel. Open restores buffered playback. */
static void close_output(rt_device_t dev)
{
    struct rt_audio_replay *replay = ((struct rt_audio_device *)dev)->replay;
    struct rt_audio_caps immediate = {
        .main_type = AUDIO_TYPE_MIXER, .sub_type = AUDIO_MIXER_EXTEND, .udata.value = 1,
    };
    amplifiers(PIN_LOW);
    rt_device_control(dev, AUDIO_CTL_CONFIGURE, &immediate);
    rt_device_close(dev);

    /* DMA is stopped. All writes are whole periods, so any unplayed pool
     * blocks are now exclusively owned by this queue. */
    const void *block;
    rt_size_t size;
    while (rt_data_queue_pop(&replay->queue, &block, &size, RT_WAITING_NO) == RT_EOK)
        rt_mp_free((void *)block);
}

static int read_reg(struct rt_i2c_bus_device *bus, uint8_t reg, uint8_t *value)
{
    struct rt_i2c_msg msgs[] = {
        {.addr = ES8311_ADDR, .flags = RT_I2C_WR, .len = 1, .buf = &reg},
        {.addr = ES8311_ADDR, .flags = RT_I2C_RD, .len = 1, .buf = value},
    };
    return rt_i2c_transfer(bus, msgs, 2) == 2 ? 0 : -RT_EIO;
}

static int prepare_port(struct rt_i2c_bus_device *bus,uint8_t port)
{
    /* This SDK's playback path programs SDPOUT (ADC, 0x0a). Set SDPIN
     * (DAC, 0x09) explicitly for standard I2S, 16-bit, left slot. */
    uint8_t data[] = {port, 0x0c};
    struct rt_i2c_msg msg = {
        .addr = ES8311_ADDR, .flags = RT_I2C_WR, .len = sizeof(data), .buf = data,
    };
    uint8_t value;
    if (rt_i2c_transfer(bus, &msg, 1) != 1 ||
        read_reg(bus, port, &value) || value != data[1] ||
        (port==DAC_INPUT && (read_reg(bus, DAC_VOLUME, &value) || value != 0xbf)))
        return -RT_EIO;
    return 0;
}

void md_audio_volume(unsigned int percent)
{
    if (percent > 100)
        percent = 100;
    if (speaker && !!percent != !!target_gain) {
        amplifiers(percent ? PIN_HIGH : PIN_LOW);
        if (!percent)
            gain = last = 0;
    }
    target_gain = (percent * 256 + 50) / 100;
}

int md_audio_init(unsigned int sample_rate)
{
    return open_output(sample_rate,true,true);
}

static int open_output(unsigned int sample_rate,bool first,bool second)
{
    struct rt_audio_caps fmt = {
        .main_type = AUDIO_TYPE_OUTPUT, .sub_type = AUDIO_DSP_PARAM,
        .udata.config = {.samplerate = OUTPUT_HZ, .channels = 2, .samplebits = 16},
    };
    /* Mixer 75 maps to ES8311's default DAC level 0xbf. Apply the user's
     * gain in PCM so the top volume step never adds gain above unity. */
    struct rt_audio_caps volume = {
        .main_type = AUDIO_TYPE_MIXER, .sub_type = AUDIO_MIXER_VOLUME, .udata.value = 75,
    };
    if (sample_rate != INPUT_HZ)
        return -RT_EINVAL;
    if (speaker)
        return 0;
    use_spk1 = first;
    use_spk2 = second;
    spk1 = rt_pin_get("PD.10");
    spk2 = rt_pin_get(AIC_I2S_CODEC_PA_PIN);
    if (spk1 < 0 || spk2 < 0)
        return -RT_EINVAL;
    rt_pin_mode(spk1, PIN_MODE_OUTPUT);
    rt_pin_mode(spk2, PIN_MODE_OUTPUT);
    amplifiers(PIN_LOW);

    struct rt_i2c_bus_device *bus = rt_i2c_bus_device_find(AIC_I2S_CODEC_ES8311_I2C);
    uint8_t hi = 0, lo = 0;
    if (!bus || read_reg(bus, 0xfd, &hi) || read_reg(bus, 0xfe, &lo) ||
        hi != 0x83 || lo != 0x11) {
        rt_kprintf("[md] ES8311 probe failed (%02x%02x), muted\n", hi, lo);
        return -RT_EIO;
    }
    rt_device_t dev = rt_device_find("i2s0_sound");
    if (!dev || dev->ref_count || rt_device_open(dev, RT_DEVICE_OFLAG_WRONLY) != RT_EOK)
        return -RT_EIO;
    struct rt_audio_replay *replay = ((struct rt_audio_device *)dev)->replay;
    if (!replay->queue.queue || !replay->buf_info.buffer ||
        rt_device_control(dev, AUDIO_CTL_CONFIGURE, &fmt) != RT_EOK ||
        rt_device_control(dev, AUDIO_CTL_CONFIGURE, &volume) != RT_EOK ||
        prepare_port(bus,DAC_INPUT)) {
        rt_device_close(dev);
        rt_kprintf("[md] ES8311 playback configuration failed\n");
        return -RT_EIO;
    }

    /* This RT-Thread driver starts on the first write. It consumes one
     * period synchronously. Only the DMA callback can take the second. */
    /* The I2S driver reuses its DMA ring across opens. Clear both halves
     * before the first transfer so resume cannot emit the previous game. */
    rt_memset(replay->buf_info.buffer, 0, replay->buf_info.total_size);
    aicos_dcache_clean_range((unsigned long *)replay->buf_info.buffer,
                             replay->buf_info.total_size);
    rt_memset(pcm, 0, sizeof(pcm));
    rt_size_t written = rt_device_write(dev, 0, pcm, sizeof(pcm));
    for (int i = 0; i < 30 && queued_blocks(replay); i++)
        rt_thread_mdelay(1);
    if (written != sizeof(pcm) || queued_blocks(replay)) {
        close_output(dev);
        rt_kprintf("[md] I2S0 DMA did not advance, muted\n");
        return -RT_EIO;
    }
    last = 0;
    queue_full = short_writes = gain = target_gain = 0;
    speaker = dev;
    if (first && second)
        rt_kprintf("[md] ES8311 %02x%02x, I2S0 48 kHz S16, DMA OK, SPK1+2\n", hi, lo);
    return 0;
}

int md_audio_test_open(bool first,bool second)
{
    if (speaker)
        return -RT_EBUSY;
    return open_output(INPUT_HZ,first,second);
}

void md_audio_test_headphones(void)
{
    /* Mute the two external PAs immediately. Leave the codec and DMA running.
     * A gain change must not re-enable either PA until the next open. */
    use_spk1 = use_spk2 = false;
    amplifiers(PIN_LOW);
}

int md_audio_test_pending(void)
{
    if (!speaker || short_writes || queue_full) return -RT_EIO;
    return (int)queued_blocks(((struct rt_audio_device *)speaker)->replay);
}

bool md_audio_space(void)
{
    if(!speaker)return false;
    struct rt_audio_replay *replay=((struct rt_audio_device *)speaker)->replay;
    unsigned queued=queued_blocks(replay);
    return queued+2<=CFG_AUDIO_REPLAY_QUEUE_COUNT && queued+2<=RT_AUDIO_REPLAY_MP_BLOCK_COUNT;
}

void md_audio_submit(const int16_t *stereo, unsigned int frames)
{
    if (!speaker || !stereo || frames != GAME_SAMPLES)
        return;

    /* Each write consumes exactly two whole blocks. This is the only
     * writer and the DMA interrupt only frees blocks. Never wait for a
     * full audio queue in the game loop. */
    if (!md_audio_space()) {
        ++queue_full;
        return;
    }
    int16_t *out = pcm;
    for (unsigned int i = 0; i < frames; ++i) {
        if (gain < target_gain)
            ++gain;
        else if (gain > target_gain)
            --gain;
        int mono = (stereo[2 * i] + stereo[2 * i + 1]) / 2;
        int sample = mono * (int)gain / 256;
        int half = (last + sample) / 2;
        *out++ = half;
        *out++ = half;
        *out++ = sample;
        *out++ = sample;
        last = sample;
    }
    if (rt_device_write(speaker, 0, pcm, sizeof(pcm)) != sizeof(pcm))
        ++short_writes;
}

void md_audio_deinit(void)
{
    if (!speaker)
        return;
    close_output(speaker);
    speaker = RT_NULL;
    rt_memset(pcm,0,sizeof(pcm));
    last=0;
    rt_kprintf("[md] audio stopped, dropped=%u full=%u short=%u\n",
               queue_full + short_writes, queue_full, short_writes);
}

/* Same ES8311 capture sequence as diag345. One consumer, half duplex. */
static rt_device_t mic;
/* The forced-write pipe holds exactly one DMA period. Allow the encoder
 * and socket to stall for one 300 ms I/O slice without losing speech. */
enum { MIC_PERIODS=20, MIC_SAMPLES=800 };
_Static_assert(RT_AUDIO_RECORD_PIPE_SIZE==MIC_SAMPLES*4,"capture period");
static struct mic_queue {
    int16_t stereo[MIC_PERIODS][MIC_SAMPLES*2];
    unsigned head,count,warmup;
    bool failed;
} *capture;
static volatile bool released;

/* Called by rt_audio_rx_done after writing the pipe. Never call the
 * blocking rt_device_read here. This interrupt is the only producer. */
static rt_err_t mic_period(rt_device_t dev,rt_size_t size)
{
    if(released || capture->failed)return RT_EOK;
    struct rt_ringbuffer *ring=&((struct rt_audio_device *)dev)->record->pipe.ringbuffer;
    unsigned next=(capture->head+capture->count)%MIC_PERIODS;
    if(size!=RT_AUDIO_RECORD_PIPE_SIZE || capture->count==MIC_PERIODS ||
       rt_ringbuffer_get(ring,(uint8_t *)capture->stereo[next],size)!=size){
        capture->failed=true;
        return -RT_EIO;
    }
    if(capture->warmup)capture->warmup--;
    else capture->count++;
    return RT_EOK;
}

void md_mic_release(void)
{
    released=true;
}

void md_mic_stop(void)
{
    if(!mic)return;
    struct rt_ringbuffer *ring=&((struct rt_audio_device *)mic)->record->pipe.ringbuffer;
    rt_device_set_rx_indicate(mic,NULL);
    rt_device_close(mic);
    rt_ringbuffer_reset(ring);
    rt_memset(ring->buffer_ptr,0,ring->buffer_size);
    rt_memset(capture,0,sizeof *capture);
    rt_free(capture);
    capture=NULL;
    mic=NULL;
}

int md_mic_start(void)
{
    rt_device_t dev=rt_device_find("i2s0_sound");
    struct rt_i2c_bus_device *bus=rt_i2c_bus_device_find(AIC_I2S_CODEC_ES8311_I2C);
    struct rt_audio_caps fmt={
        .main_type=AUDIO_TYPE_INPUT,.sub_type=AUDIO_DSP_PARAM,
        .udata.config={.samplerate=OUTPUT_HZ,.channels=2,.samplebits=16}
    };
    if(!dev || !bus || dev->ref_count || dev->rx_indicate ||
       !((struct rt_audio_device *)dev)->record)return -RT_EIO;
    capture=rt_calloc(1,sizeof *capture);
    if(!capture)return -RT_ENOMEM;
    if(rt_device_open(dev,RT_DEVICE_OFLAG_RDWR)!=RT_EOK){
        rt_free(capture);
        capture=NULL;
        return -RT_EIO;
    }
    capture->warmup=3;
    released=false;
    mic=dev;
    rt_ringbuffer_reset(&((struct rt_audio_device *)dev)->record->pipe.ringbuffer);
    if(rt_device_set_rx_indicate(dev,mic_period)!=RT_EOK ||
       rt_device_control(dev,AUDIO_CTL_CONFIGURE,&fmt)!=RT_EOK || prepare_port(bus,0x0a)){
        md_mic_stop();
        return -RT_EIO;
    }
    return 0;
}

/* Return immediately on an empty queue so release and cancel remain responsive. */
int md_mic_read(int16_t *mono,unsigned limit)
{
    if(!mic || !mono || limit<MIC_SAMPLES)return -1;
    rt_base_t level=rt_hw_interrupt_disable();
    bool failed=capture->failed;
    unsigned count=capture->count;
    rt_hw_interrupt_enable(level);
    if(failed)return -1;
    if(!count)return 0;
    /* Keep this slot reserved until the copy finishes, with IRQs enabled. */
    const int16_t *stereo=capture->stereo[capture->head];
    for(unsigned i=0;i<MIC_SAMPLES;i++)mono[i]=stereo[2*i];
    level=rt_hw_interrupt_disable();
    capture->head=(capture->head+1)%MIC_PERIODS;
    capture->count--;
    rt_hw_interrupt_enable(level);
    return MIC_SAMPLES;
}
