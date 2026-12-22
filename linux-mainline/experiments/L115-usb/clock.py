from pathlib import Path
import sys
p=Path(sys.argv[1])
s=p.read_text().replace('#include "common.h"', '#include "common.h"\n#include "qdsp6/q6afe.h"\n#include <dt-bindings/sound/qcom,q6dsp-lpass-ports.h>')
anchor='static const struct snd_soc_ops apq8096_ops = {'
assert s.count(anchor)==1
s=s.replace(anchor,r"""static int g3_quat_startup(struct snd_pcm_substream *substream)
{
 struct snd_soc_pcm_runtime *rtd = snd_soc_substream_to_rtd(substream);
 struct snd_soc_dai *cpu = snd_soc_rtd_to_cpu(rtd, 0);
 int ret;
 if (cpu->id != QUATERNARY_MI2S_RX)
  return 0;
 ret = snd_soc_dai_set_fmt(cpu, SND_SOC_DAIFMT_BP_FP | SND_SOC_DAIFMT_I2S);
 if (ret) return ret;
 ret = snd_soc_dai_set_sysclk(cpu, Q6AFE_LPASS_CLK_ID_QUAD_MI2S_IBIT,
                               48000 * 2 * 16, SNDRV_PCM_STREAM_PLAYBACK);
 dev_info(cpu->dev, "L097 QUAT BCLK 1536000 rc=%d\\n", ret);
 return ret;
}

static void g3_quat_shutdown(struct snd_pcm_substream *substream)
{
 struct snd_soc_pcm_runtime *rtd = snd_soc_substream_to_rtd(substream);
 struct snd_soc_dai *cpu = snd_soc_rtd_to_cpu(rtd, 0);
 if (cpu->id == QUATERNARY_MI2S_RX)
  snd_soc_dai_set_sysclk(cpu, Q6AFE_LPASS_CLK_ID_QUAD_MI2S_IBIT, 0, SNDRV_PCM_STREAM_PLAYBACK);
}

"""+anchor+"""
 .startup = g3_quat_startup,
 .shutdown = g3_quat_shutdown,""")
s=s.replace('ret = snd_soc_dai_get_channel_map(codec_dai,','if (cpu_dai->id == QUATERNARY_MI2S_RX) return 0;\n\tret = snd_soc_dai_get_channel_map(codec_dai,')
s=s.replace('snd_soc_dai_set_channel_map(codec_dai,','if (snd_soc_rtd_to_cpu(rtd, 0)->id == QUATERNARY_MI2S_RX) return 0;\n\tsnd_soc_dai_set_channel_map(codec_dai,')
p.write_text(s)
