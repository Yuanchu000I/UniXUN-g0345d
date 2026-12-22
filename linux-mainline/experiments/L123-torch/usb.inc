
/* Temporary USB2 SDP diagnostic. No high-current mode, override or voltage changes. */
static enum power_supply_property usb_props[] = { POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT };
static void sdp_restore(struct probe_state *p)
{
 unsigned int cmd;
 if (!p->changed) return;
 if (!regmap_update_bits(p->map,0x1340,BIT(1),0) &&
     !regmap_read(p->map,0x1340,&cmd) && !(cmd & BIT(1))) {
  p->changed=false;
  dev_info(&p->sdev->dev,"L076 restored cmd=%02x\n",cmd);
 } else {
  dev_err(&p->sdev->dev,"L076 restore failed\n");
  mod_delayed_work(system_wq,&p->guard,HZ);
 }
}
static bool sdp_ok(struct probe_state *p,unsigned int expected)
{
 unsigned int cmd,cfg,usb,bat,icl,chg,rt;
 if(regmap_read(p->map,0x1010,&rt) || regmap_read(p->map,0x1340,&cmd) || regmap_read(p->map,0x13f4,&cfg) ||
    regmap_read(p->map,0x1310,&usb) || regmap_read(p->map,0x1210,&bat) ||
    regmap_read(p->map,0x1309,&icl) || regmap_read(p->map,0x100e,&chg)){
  dev_err(&p->sdev->dev,"L076 status read failed\n");
  return false;
 }
 /* Start only from the measured USB2 baseline. Keep fast phase,
  * no hold-off and unchanged battery and charger real-time flags.
  * Allow the observed transition only after changing the selector. */
 if(p->budget!=500000 || cmd!=expected || cfg!=0x19 || usb!=4 || bat || rt!=0x10 ||
    (expected==8 && (icl!=0x16 || chg!=0x85)) ||
    (expected==10 && ((icl!=0x16 && icl!=0x26) ||
                      (chg!=0x85 && chg!=0x05))) ||
    (expected!=8 && expected!=10)){
  dev_err(&p->sdev->dev,"L076 check cmd=%02x cfg=%02x usb=%02x bat=%02x icl=%02x chg=%02x rt=%02x budget=%d\n",
   cmd,cfg,usb,bat,icl,chg,rt,p->budget);
  return false;
 }
 return true;
}
static void sdp_guard(struct work_struct *work)
{
 struct probe_state *p=container_of(to_delayed_work(work),struct probe_state,guard);
 mutex_lock(&p->lock);
 if(p->changed){
  if(!p->valid || time_after_eq(jiffies,p->expires) || p->uv<=3500000 || p->uv>=4200000 || time_after_eq(jiffies,p->until) || ktime_get_boottime_ns()>=p->deadline_ns || !sdp_ok(p,0x0a)) sdp_restore(p);
  else schedule_delayed_work(&p->guard,HZ);
 }
 mutex_unlock(&p->lock);
}
static int usb_get(struct power_supply *psy,enum power_supply_property prop,union power_supply_propval *v)
{
 struct probe_state *p=power_supply_get_drvdata(psy);
 v->intval=READ_ONCE(p->budget);
 return 0;
}
/* Arm only after removal of the PC budget and a new 500 mA
 * configuration. A fault on a still configured port stays latched. */
static void sdp_reconnect(struct probe_state *p, int ua)
{
 if (!p->eligible || p->waiting || p->retry)
  return;
 if (p->budget==500000 && ua>=0 && ua<500000 && (p->changed || p->used))
  p->unplugged=true;
 if (p->budget!=500000 && ua==500000 && !p->changed) {
  p->unplugged=false;
  p->resumed=false;
  p->used=false;
  p->plug_after=jiffies+5*HZ;
  p->plug_pending=true;
  dev_info(&p->sdev->dev,"L109 pc replug armed\n");
 }
}
static void sdp_budget(struct probe_state *p,int ua)
{
 sdp_reconnect(p,ua);
 if(p->retry && !ua)p->dropped=true;
 if(p->resumed && ua!=500000)p->used=true;
 if(p->waiting && (!ua || time_after_eq(jiffies,p->wait_end)))p->waiting=false;
 if(p->waiting && ua==500000){
  p->waiting=false;
  p->settle=jiffies+12*HZ;
  p->resumed=true;
  p->used=false;
  dev_info(&p->sdev->dev,"L076 late USB reconfiguration\n");
 }
 if (p->plug_pending && ua!=500000) { p->plug_pending=false; }
 p->budget=ua;
 dev_info(&p->sdev->dev,"L076 budget=%d\n",ua);
 if(ua!=500000)sdp_restore(p);
}
static int usb_set(struct power_supply *psy,enum power_supply_property prop,const union power_supply_propval *v)
{
 struct probe_state *p=power_supply_get_drvdata(psy);
 if(prop!=POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT)return -EINVAL;
 mutex_lock(&p->lock);
 sdp_budget(p,v->intval);
 mutex_unlock(&p->lock);
 return 0;
}
static const struct power_supply_desc sdp_desc={
 .name="g0345d-sdp",.type=POWER_SUPPLY_TYPE_USB,
 .properties=usb_props,.num_properties=ARRAY_SIZE(usb_props),
 .get_property=usb_get,.set_property=usb_set
};
static ssize_t pulse_store(struct device *dev,struct device_attribute *attr,const char *buf,size_t count)
{
 struct probe_state *p=dev_get_drvdata(dev);
 int rc=-EPERM;
 mutex_lock(&p->lock);
 if(sysfs_streq(buf,"stop")){
  p->unplugged=false; p->plug_pending=false; p->waiting=false; p->retry=false; p->used=true;
  sdp_restore(p);
  rc=p->changed?-EIO:0;
 } else if(sysfs_streq(buf,"test_drop")){
  p->unplugged=false; p->plug_pending=false; p->waiting=false; p->retry=false; p->used=true;
  sdp_budget(p,0);
  rc=p->changed?-EIO:0;
 }
 mutex_unlock(&p->lock);
 return rc?rc:count;
}
static void sdp_auto(struct probe_state *p)
{
 struct device *dev=&p->sdev->dev;
 int rc;
 mutex_lock(&p->lock);
 /* A fresh validated battery sample renews only an existing SDP
  * selection. Expired leases never renew. No fallback to high current. */
 if(p->changed && p->eligible && p->budget==500000 && p->valid &&
    time_before(jiffies,p->expires) && time_before(jiffies,p->until) &&
    ktime_get_boottime_ns()<p->deadline_ns && p->uv>3500000 && p->uv<4200000 &&
    sdp_ok(p,10)){
  p->until=jiffies+30*HZ;
  p->deadline_ns=ktime_get_boottime_ns()+30ULL*NSEC_PER_SEC;
 }
 if(p->eligible && (!p->plug_pending || time_after_eq(jiffies,p->plug_after)) && p->budget==500000 && !p->used && p->valid &&
           time_before(jiffies,p->expires) && p->uv>3500000 && p->uv<4200000 &&
           p->samples>=3 && (!p->resumed || (time_after_eq(jiffies,p->settle) && (time_before(jiffies,p->until) && ktime_get_boottime_ns()<p->deadline_ns))) && sdp_ok(p,8)){
  p->unplugged=false; p->plug_pending=false; p->waiting=false; p->retry=false; p->used=true;
  if(!p->resumed){
   p->until=jiffies+30*HZ;
   p->deadline_ns=ktime_get_boottime_ns()+30ULL*NSEC_PER_SEC;
  } else {
   p->rearms++;
   dev_info(dev,"L076 rearm attempt=%u\n",p->rearms);
  }
  p->changed=true;
  schedule_delayed_work(&p->guard,HZ);
  rc=regmap_update_bits(p->map,0x1340,BIT(1),BIT(1));
  if(rc)dev_err(dev,"L076 command failed rc=%d\n",rc);
  if(rc || !sdp_ok(p,10)){sdp_restore(p);}
  else dev_info(dev,"L076 USB2 configured auto cmd=0a\n");
 }
 mutex_unlock(&p->lock);
}
static DEVICE_ATTR_WO(pulse);
static void sdp_shutdown(struct platform_device *s)
{
 struct probe_state *p=dev_get_drvdata(&s->dev);
 mutex_lock(&p->lock);
 p->unplugged=false; p->plug_pending=false; p->waiting=false; p->retry=false; p->used=true;
 sdp_restore(p);
 mutex_unlock(&p->lock);
}

static int sdp_pm(struct notifier_block *nb,unsigned long event,void *unused)
{
 struct probe_state *p=container_of(nb,struct probe_state,pm_nb);
 bool failed;
 if(event==PM_POST_SUSPEND){
  mutex_lock(&p->lock);
  if(p->retry && p->dropped && !p->changed && p->budget!=500000){
   p->waiting=true;
   p->wait_end=jiffies+5*HZ;
  }
  if(p->retry && p->dropped && !p->changed && p->budget==500000){
   p->settle=jiffies+12*HZ;
   p->resumed=true;
   p->used=false;
   dev_info(&p->sdev->dev,"L076 reconfigured, waiting for fresh sample\n");
  }
  p->retry=false;
  mutex_unlock(&p->lock);
  return NOTIFY_OK;
 }
 if(event!=PM_SUSPEND_PREPARE)return NOTIFY_DONE;
 mutex_lock(&p->lock);
 p->waiting=false;
 p->retry=p->changed && p->rearms<3 && (time_before(jiffies,p->until) && ktime_get_boottime_ns()<p->deadline_ns) && sdp_ok(p,10);
 p->dropped=false;
 p->used=true;
 sdp_restore(p);
 if(p->changed)p->retry=false;
 failed=p->changed;
 mutex_unlock(&p->lock);
 return failed ? NOTIFY_BAD : NOTIFY_OK;
}
static void sdp_unregister(void *data)
{
 struct probe_state *p=data;
 unregister_pm_notifier(&p->pm_nb);
}
