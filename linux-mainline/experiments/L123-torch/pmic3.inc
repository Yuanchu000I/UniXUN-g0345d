/* G0345D PMI8994 pmic@3: safe torch (0xd300, <=100mA) and ERM vibrator (0xc000, <=500ms). */
#include <linux/leds.h>
struct g3_pmic3 {
 struct device *dev;
 struct regmap *map;
 struct mutex lock;
 struct delayed_work vibe_off;
 struct delayed_work torch_keep;
 unsigned int torch_val;
 struct led_classdev torch;
 struct led_classdev vibe;
 bool has_hap;
 bool has_flash;
 char last_dbg[256];
};
static struct g3_pmic3 *g3_pmic3_inst;
static ssize_t hap_dbg_show(struct device *dev, struct device_attribute *attr, char *buf)
{
 struct g3_pmic3 *m = g3_pmic3_inst;
 u8 hi[128]={};
 int pos=0, i;
 if (!m || !m->has_hap) return -ENODEV;
 for (i=0; i<128; i+=16) regmap_bulk_read(m->map, 0xc080+i, hi+i, 16);
 for (i=0; i<128; i+=16)
  pos += sysfs_emit_at(buf, pos, "%02x: %*phN\n", 0x80+i, 16, hi+i);
 pos += sysfs_emit_at(buf, pos, "last=%s\n", m->last_dbg);
 return pos;
}
static DEVICE_ATTR_RO(hap_dbg);
static void g3_hap_stop(struct g3_pmic3 *m)
{
 if (!m->has_hap) return;
 regmap_write(m->map, 0xc070, 0x00);
 regmap_write(m->map, 0xc046, 0x00);
}
static void g3_hap_work(struct work_struct *w)
{
 struct g3_pmic3 *m = container_of(to_delayed_work(w), struct g3_pmic3, vibe_off);
 mutex_lock(&m->lock);
 g3_hap_stop(m);
 mutex_unlock(&m->lock);
}
static void g3_hap_pulse(struct g3_pmic3 *m, unsigned int ms)
{
 if (!m->has_hap) return;
 if (ms == 0) {
  cancel_delayed_work_sync(&m->vibe_off);
  mutex_lock(&m->lock);
  g3_hap_stop(m);
  mutex_unlock(&m->lock);
  return;
 }
 if (ms < 10) ms = 10;
 if (ms > 500) ms = 500;
 cancel_delayed_work_sync(&m->vibe_off);
 mutex_lock(&m->lock);
 int rc_sc, rc_act, rc_vm, rc_en, rc_pl;
 rc_sc = regmap_write(m->map, 0xc05b, 0x01);
 regmap_write(m->map, 0xc05b, 0x00);
 regmap_write(m->map, 0xc048, 0x01); /* EN_CTL3 / ERM */
 rc_act = regmap_write(m->map, 0xc04c, 0x01); /* ACT_TYPE = ERM */
 rc_vm = regmap_write(m->map, 0xc051, 0x38); /* VMAX_CFG = 28<<1 ~= 3.25V */
 regmap_write(m->map, 0xc052, 0x01); /* ILIM_CFG */
 rc_en = regmap_write(m->map, 0xc046, 0x80); /* EN_CTL = HAP_EN */
 rc_pl = regmap_write(m->map, 0xc070, 0x80); /* PLAY_REG = PLAY */
 {
  u8 st[4]={}, cfg[16]={}, pl[4]={};
  unsigned int r70=0;
  regmap_read(m->map, 0xc070, &r70);
  regmap_bulk_read(m->map, 0xc00a, st, 4);
  regmap_bulk_read(m->map, 0xc046, cfg, 16);
  regmap_bulk_read(m->map, 0xc070, pl, 4);
  snprintf(m->last_dbg, sizeof(m->last_dbg), "rc=%d,%d,%d,%d,%d r70=%02x st=%*phN cfg=%*phN pl=%*phN",
   rc_sc, rc_act, rc_vm, rc_en, rc_pl, r70, 4, st, 16, cfg, 4, pl);
 }
 mutex_unlock(&m->lock);
 dev_info(m->dev, "L118 vibe pulse %u ms %s\n", ms, m->last_dbg);
 schedule_delayed_work(&m->vibe_off, msecs_to_jiffies(ms));
}
static int g3_vibe_set(struct led_classdev *cdev, enum led_brightness b)
{
 struct g3_pmic3 *m = container_of(cdev, struct g3_pmic3, vibe);
 g3_hap_pulse(m, b ? (unsigned int)b : 0);
 return 0;
}
static ssize_t torch_dbg_show(struct device *dev, struct device_attribute *attr, char *buf)
{
 struct g3_pmic3 *m = g3_pmic3_inst;
 u8 sts[8]={}, cfg[16]={};
 if (!m || !m->has_flash) return -ENODEV;
 regmap_bulk_read(m->map, 0xd308, sts, 8);
 regmap_bulk_read(m->map, 0xd340, cfg, 16);
 return sysfs_emit(buf, "sts=%*phN cfg=%*phN\n", 8, sts, 16, cfg);
}
static DEVICE_ATTR_RO(torch_dbg);
static void g3_torch_keep_work(struct work_struct *w)
{
 struct g3_pmic3 *m = container_of(to_delayed_work(w), struct g3_pmic3, torch_keep);
 mutex_lock(&m->lock);
 if (m->has_flash && m->torch_val > 0) {
  regmap_write(m->map, 0xd340, 0x7f);
  regmap_write(m->map, 0xd347, 0xc0);
  schedule_delayed_work(&m->torch_keep, msecs_to_jiffies(600));
 }
 mutex_unlock(&m->lock);
}
static int g3_torch_set(struct led_classdev *cdev, enum led_brightness b)
{
 struct g3_pmic3 *m = container_of(cdev, struct g3_pmic3, torch);
 unsigned int val = (unsigned int)b;
 if (!m->has_flash) return -ENODEV;
 if (val > 8) val = 8; /* cap ~100 mA */
 cancel_delayed_work_sync(&m->torch_keep);
 mutex_lock(&m->lock);
 m->torch_val = val;
 if (val == 0) {
  regmap_write(m->map, 0xd347, 0x00); /* FLASH_LED_STROBE_CTRL off */
  regmap_write(m->map, 0xd346, 0x60); /* FLASH_MODULE_ENABLE_CTRL off */
  regmap_write(m->map, 0xd342, 0x00); /* FLASH_LED0_CURRENT */
  regmap_write(m->map, 0xd343, 0x00); /* FLASH_LED1_CURRENT */
 } else {
  regmap_write(m->map, 0xd340, 0x7f); /* FLASH_SAFETY_TIMER max (1.28s) */
  regmap_write(m->map, 0xd348, 0x00); /* FLASH_LED_TMR_CTRL continuous */
  regmap_write(m->map, 0xd342, val);  /* FLASH_LED0_CURRENT (12.5mA/step) */
  regmap_write(m->map, 0xd343, val);  /* FLASH_LED1_CURRENT (12.5mA/step) */
  regmap_write(m->map, 0xd346, 0xe0); /* FLASH_MODULE_ENABLE_CTRL: BIT(7) | 0x60 */
  regmap_write(m->map, 0xd347, 0xc0); /* FLASH_LED_STROBE_CTRL: LED0 + LED1 SW strobe */
  schedule_delayed_work(&m->torch_keep, msecs_to_jiffies(600));
 }
 mutex_unlock(&m->lock);
 dev_info(m->dev, "L123 torch=%u\n", val);
 return 0;
}
static int g3_pmic3_probe(struct platform_device *s, struct regmap *pm)
{
 struct g3_pmic3 *m;
 u8 hid[2]={}, fid[2]={};
 int rc;
 m = devm_kzalloc(&s->dev, sizeof(*m), GFP_KERNEL);
 if (!m) return -ENOMEM;
 m->dev = &s->dev;
 m->map = pm;
 mutex_init(&m->lock);
 INIT_DELAYED_WORK(&m->vibe_off, g3_hap_work);
 INIT_DELAYED_WORK(&m->torch_keep, g3_torch_keep_work);
 regmap_bulk_read(pm, 0xc004, hid, 2);
 regmap_bulk_read(pm, 0xd304, fid, 2);
 m->has_hap = (hid[0] == 0x15 && hid[1] == 0x09);
 m->has_flash = (fid[0] == 0x18 && fid[1] == 0x01);
 g3_pmic3_inst = m;
 dev_info(&s->dev, "L111 pmic3 hap=%d(%02x/%02x) flash=%d(%02x/%02x)\n",
  m->has_hap, hid[0], hid[1], m->has_flash, fid[0], fid[1]);
 if (m->has_hap) {
  g3_hap_stop(m);
  m->vibe.name = "g0345d:vibrator";
  m->vibe.max_brightness = 500;
  m->vibe.brightness_set_blocking = g3_vibe_set;
  rc = devm_led_classdev_register(&s->dev, &m->vibe);
  if (rc) dev_err(&s->dev, "L111 vibe led rc=%d\n", rc);
  else device_create_file(m->vibe.dev, &dev_attr_hap_dbg);
 }
 if (m->has_flash) {
  regmap_write(pm, 0xd347, 0x00);
  m->torch.name = "g0345d:torch";
  m->torch.max_brightness = 8;
  m->torch.brightness_set_blocking = g3_torch_set;
  rc = devm_led_classdev_register(&s->dev, &m->torch);
  if (rc) dev_err(&s->dev, "L111 torch led rc=%d\n", rc);
  else device_create_file(m->torch.dev, &dev_attr_torch_dbg);
 }
 if (!m->has_hap && !m->has_flash) return -ENODEV;
 return 0;
}
