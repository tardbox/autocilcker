#include <errno.h>
#include <fcntl.h>
#include <gtk/gtk.h>
#include <linux/input-event-codes.h>
#include <linux/uinput.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int fd;
int triggerKey;

guint click_timer_id = 0;

GtkWidget *clicksPerSecondInput, *keyListeningButton;
GtkWidget *leftClick, *rightClick;
GtkWidget *window;

void cleanupDevices(int sig) {
  if (fd > 0) {
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
  }
  exit(0);
}

void emit(int fd, int type, int code, int val) {
  struct input_event ie;

  ie.type = type;
  ie.code = code;
  ie.value = val;
  /* timestamp values below are ignored */
  ie.time.tv_sec = 0;
  ie.time.tv_usec = 0;

  write(fd, &ie, sizeof(ie));
}

gboolean click_once(gpointer user_data) {
  int button = GPOINTER_TO_INT(user_data);
  emit(fd, EV_KEY, button, 1);
  emit(fd, EV_SYN, SYN_REPORT, 0);
  emit(fd, EV_KEY, button, 0);
  emit(fd, EV_SYN, SYN_REPORT, 0);
  return TRUE;
}

void startClicking(GtkWidget *widget, gpointer user_data) {
  const char *cps_text = gtk_editable_get_text(GTK_EDITABLE(clicksPerSecondInput));

  char *endptr;
  errno = 0; // reset errno before call
  long cps_long = strtol(cps_text, &endptr, 10);

  if (cps_text == NULL || *cps_text == '\0') {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("idiot");
    gtk_alert_dialog_set_detail(dialog, "please enter CPS");
    gtk_alert_dialog_choose(dialog, GTK_WINDOW(window), NULL, NULL, NULL);
    return;
  }

  if (click_timer_id != 0) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("idiot");
    gtk_alert_dialog_set_detail(dialog, "its already running");
    gtk_alert_dialog_choose(dialog, GTK_WINDOW(window), NULL, NULL, NULL);

    return;
  }

  int cps = (int)cps_long;
  guint delay_ms = (guint)(1000.0 / cps);

  int button = gtk_check_button_get_active(GTK_CHECK_BUTTON(leftClick))
                   ? BTN_LEFT
                   : BTN_RIGHT;

  click_timer_id =
      g_timeout_add(delay_ms, click_once, GINT_TO_POINTER(button));

  printf("click_timer_id = %u\n", click_timer_id);
}

void stopClicking() {
  if (click_timer_id != 0) {
    g_source_remove(click_timer_id);
    click_timer_id = 0;
  } else {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("idiot");
    gtk_alert_dialog_set_detail(dialog, "its not even running");
    gtk_alert_dialog_choose(dialog, GTK_WINDOW(window), NULL, NULL, NULL);
  }
}

int triggerKey = KEY_F6; // default, you can let user set it
pthread_t key_thread;

gboolean startClickingWrapper(gpointer user_data) {
    startClicking(NULL, user_data);
    return FALSE; // run once
}

void *keyboard_listener(void *arg) {
  const char *device = "/dev/input/event2"; // your keyboard device
  int kfd = open(device, O_RDONLY);
  if (kfd < 0) {
    perror("Cannot open keyboard device");
    return NULL;
  }

  struct input_event ev;
  while (read(kfd, &ev, sizeof(ev)) > 0) {
    if (ev.type == EV_KEY && ev.value == 1) { // key press
      if (ev.code == triggerKey) {
        if (click_timer_id == 0) {
          g_idle_add(startClickingWrapper, NULL);
        } else {
          stopClicking();
        }
      }
    }
  }

  close(kfd);
  return NULL;
}

static void activate(GtkApplication *app, gpointer user_data) {
  GtkWidget *startClickingButton, *stopClickingButton;
  GtkWidget *box;

  window = gtk_application_window_new(app);
  gtk_window_set_title(GTK_WINDOW(window), "autocilcker");
  gtk_window_set_default_size(GTK_WINDOW(window), 170, 400);
  gtk_window_present(GTK_WINDOW(window));

  box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
  gtk_window_set_child(GTK_WINDOW(window), box);

  leftClick = gtk_check_button_new_with_label("Left Click");
  gtk_box_append(GTK_BOX(box), leftClick);

  rightClick = gtk_check_button_new_with_label("Right Click");
  gtk_box_append(GTK_BOX(box), rightClick);

  gtk_check_button_set_active(GTK_CHECK_BUTTON(leftClick), TRUE);

  gtk_check_button_set_group(GTK_CHECK_BUTTON(rightClick),
                             GTK_CHECK_BUTTON(leftClick));

  clicksPerSecondInput = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(clicksPerSecondInput), "CPS");
  gtk_entry_set_max_length(GTK_ENTRY(clicksPerSecondInput), 4);
  gtk_box_append(GTK_BOX(box), clicksPerSecondInput);

  keyListeningButton = gtk_button_new();
  gtk_button_set_label(GTK_BUTTON(keyListeningButton), "Input Trigger Key");
  gtk_box_append(GTK_BOX(box), keyListeningButton);

  startClickingButton = gtk_button_new();
  gtk_button_set_label(GTK_BUTTON(startClickingButton), "Start Clicking!");
  g_signal_connect(startClickingButton, "clicked", G_CALLBACK(startClicking),
                   NULL);
  gtk_box_append(GTK_BOX(box), startClickingButton);

  stopClickingButton = gtk_button_new();
  gtk_button_set_label(GTK_BUTTON(stopClickingButton), "Stop Clicking");
  g_signal_connect(stopClickingButton, "clicked", G_CALLBACK(stopClicking),
                   NULL);
  gtk_box_append(GTK_BOX(box), stopClickingButton);
}

int main(int argc, char **argv) {
  if (getuid() != 0) {
    printf("Error: Root privileges required for uinput access\n");
    printf("Please run with root access.\n");
    return 1;
  }

  signal(SIGINT, cleanupDevices);
  signal(SIGTERM, cleanupDevices);

  // i stole this part of the code from the linux documentation

  struct uinput_setup usetup;

  fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);

  ioctl(fd, UI_SET_EVBIT, EV_KEY);
  ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);

  memset(&usetup, 0, sizeof(usetup));
  usetup.id.bustype = BUS_USB;
  usetup.id.vendor = 0x1234;  // sample vendor
  usetup.id.product = 0x5678; // sample product
  strcpy(usetup.name, "autocilcker device");

  ioctl(fd, UI_DEV_SETUP, &usetup);
  ioctl(fd, UI_DEV_CREATE);

  GtkApplication *app;
  int status;

  pthread_create(&key_thread, NULL, keyboard_listener, NULL);

  app = gtk_application_new("sh.com.tardbox.autocilcker", G_APPLICATION_DEFAULT_FLAGS);
  g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);

  status = g_application_run(G_APPLICATION(app), argc, argv);
  g_object_unref(app);

  return status;
}