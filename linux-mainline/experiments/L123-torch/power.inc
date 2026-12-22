/* A phone-sized sheet for the actions this board exposes. */
#include <sys/file.h>
static const char *methods[]={"Suspend","Reboot","PowerOff"};
static const char *titles[]={"睡眠","重新启动","关机"};
static GtkWidget *choices[3],*dismiss;
static int armed=-1;
static guint timer;
static gint64 confirm_after;
static gboolean in_flight;
static GDBusConnection *sysbus;
static void log_power(const char *s){
 int f=open("/run/svc/events",O_APPEND|O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
 if(f>=0){dprintf(f,"P2 power ui %s\n",s);close(f);}
}
static gboolean disarm(gpointer ptr){
 armed=-1;timer=0;
 if(closing)return G_SOURCE_REMOVE;
 for(int i=0;i<3;i++)gtk_button_set_label(GTK_BUTTON(choices[i]),titles[i]);
 gtk_button_set_label(GTK_BUTTON(dismiss),"取消");
 note("短按电源键可熄屏或亮屏。");
 return G_SOURCE_REMOVE;
}
static void abort_dialog(GtkButton *btn,gpointer user){
 if(!in_flight)close_panel(NULL,NULL);
}
static void done_action(GObject *obj,GAsyncResult *res,gpointer data){
 GError *err=NULL;
 GVariant *reply=g_dbus_connection_call_finish(G_DBUS_CONNECTION(obj),res,&err);
 if(reply){
  log_power("accepted");g_variant_unref(reply);
  close_panel(NULL,NULL);return;
 }
 log_power("refused");
 in_flight=FALSE;
 for(int i=0;i<3;i++)gtk_widget_set_sensitive(choices[i],TRUE);
 gtk_widget_set_sensitive(dismiss,TRUE);
 disarm(NULL);
 char *reason=err?g_dbus_error_get_remote_error(err):NULL;
 if(reason&&strstr(reason,"Inhibited"))note("有应用正在阻止此操作，请稍后再试。");
 else if(reason&&strstr(reason,"SleepVerb"))note("当前状态不允许睡眠，请检查电量。");
 else note("操作未完成，请稍后再试。");
 g_free(reason);g_clear_error(&err);
}
static void pressed(GtkButton *b,gpointer ptr){
 int i=GPOINTER_TO_INT(ptr);
 if(closing||in_flight||i<0||i>2)return;
 if(!sysbus){note("电源服务尚未就绪");return;}
 if(timer){g_source_remove(timer);timer=0;}
 if(i>0&&armed!=i){
  disarm(NULL);armed=i;confirm_after=g_get_monotonic_time()+400000;
  gtk_button_set_label(b,i==1?"再次轻点以重启":"再次轻点以关机");
  note("请先保存文件。此操作会关闭所有应用。");
  timer=g_timeout_add_seconds(8,disarm,NULL);return;
 }
 if(i>0&&g_get_monotonic_time()<confirm_after){
  timer=g_timeout_add_seconds(8,disarm,NULL);return;
 }
 in_flight=TRUE;
 for(int j=0;j<3;j++)gtk_widget_set_sensitive(choices[j],FALSE);
 gtk_widget_set_sensitive(dismiss,FALSE);
 note("正在提交请求…");
 log_power(methods[i]);
 g_dbus_connection_call(sysbus,"org.freedesktop.login1","/org/freedesktop/login1",
  "org.freedesktop.login1.Manager",methods[i],g_variant_new("(b)",TRUE),
  G_VARIANT_TYPE_UNIT,G_DBUS_CALL_FLAGS_NO_AUTO_START,4000,NULL,done_action,NULL);
}
static gboolean key_dismiss(gpointer data){
 if(closing)return G_SOURCE_REMOVE;
 if(!in_flight && (unlink("/run/g3-power/cancel-menu")==0||unlink("/run/g3-power/menu")==0)){
  close_panel(NULL,NULL);return G_SOURCE_REMOVE;
 }
 return G_SOURCE_CONTINUE;
}
static void add_power(GtkWidget *box){
 sysbus=g_bus_get_sync(G_BUS_TYPE_SYSTEM,NULL,NULL);
 GtkWidget *list=block(box,GTK_ORIENTATION_VERTICAL,12,"group");
 for(int i=0;i<3;i++){
  GtkWidget *item=gtk_button_new_with_label(titles[i]);choices[i]=item;
  gtk_widget_set_size_request(item,-1,60);
  const char *klass=i==2?"shutdown":i==1?"restart":"sleep";
  gtk_style_context_add_class(gtk_widget_get_style_context(item),klass);
  g_signal_connect(item,"clicked",G_CALLBACK(pressed),GINT_TO_POINTER(i));
  put(list,item,FALSE);
 }
 dismiss=gtk_button_new_with_label("取消");put(box,dismiss,FALSE);
 g_signal_connect(dismiss,"clicked",G_CALLBACK(abort_dialog),NULL);
 hint=label("短按电源键可熄屏或亮屏。","caption");
 gtk_label_set_line_wrap(GTK_LABEL(hint),TRUE);
 gtk_label_set_max_width_chars(GTK_LABEL(hint),25);
 put(box,hint,FALSE);
 g_timeout_add(150,key_dismiss,NULL);
 log_power("opened");
}
static void open_power(GtkButton *b,gpointer data){
 if(!g_spawn_command_line_async("/bin/bash /run/svc/apps.sh power",NULL))note("无法打开电源菜单");
}
