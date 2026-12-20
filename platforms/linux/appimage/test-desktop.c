#define main desktop_main
#include "nzbget-desktop.c"
#undef main

#include <glib/gstdio.h>

static void
wait_for_command(Desktop *desktop)
{
	gint64 deadline = g_get_monotonic_time() + 10 * G_TIME_SPAN_SECOND;
	while ((desktop->busy || desktop->status_pending) && g_get_monotonic_time() < deadline)
	{
		while (g_main_context_iteration(NULL, FALSE)) {}
		g_usleep(10000);
	}
	g_assert_false(desktop->busy);
	g_assert_false(desktop->status_pending);
}

static gboolean
close_error_dialog(gpointer data)
{
	(void)data;
	GList *windows = gtk_window_list_toplevels();
	for (GList *item = windows; item; item = item->next)
	{
		if (GTK_IS_DIALOG(item->data))
		{
			gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_CLOSE);
			g_list_free(windows);
			return G_SOURCE_REMOVE;
		}
	}
	g_list_free(windows);
	return G_SOURCE_CONTINUE;
}

int
main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	GError *error = NULL;
	char *dir = g_dir_make_tmp("nzbget-tray-test-XXXXXX", &error);
	g_assert_no_error(error);
	char *binary = g_build_filename(dir, "nzbget", NULL);
	char *config = g_build_filename(dir, "nzbget.conf", NULL);
	char *log = g_build_filename(dir, "commands", NULL);
	const char *script =
		"#!/bin/sh\n"
		"printf '%s\\n' \"$3 $4\" >> \"$TEST_LOG\"\n"
		"if [ \"$3\" = -L ]; then\n"
		"  printf 'Current download rate: 3 MB/s\\nServer state: Downloading\\n'\n"
		"fi\n"
		"if [ \"${TEST_FAIL:-}\" = \"$3 $4\" ]; then echo failed >&2; exit 1; fi\n";
	g_assert_true(g_file_set_contents(binary, script, -1, &error));
	g_assert_no_error(error);
	g_assert_cmpint(g_chmod(binary, 0700), ==, 0);
	g_setenv("NZBGET_DESKTOP_BINARY", binary, TRUE);
	g_setenv("NZBGET_DESKTOP_CONFIG", config, TRUE);
	g_setenv("TEST_LOG", log, TRUE);

	Desktop desktop = {0};
	desktop.application = gtk_application_new("com.nzbget.appimage.test", G_APPLICATION_FLAGS_NONE);
	g_assert_true(g_application_register(G_APPLICATION(desktop.application), NULL, &error));
	g_assert_no_error(error);
	desktop.window = gtk_application_window_new(desktop.application);
	desktop.settings_path = g_build_filename(dir, "desktop.ini", NULL);
	desktop.preference = gtk_check_menu_item_new();
	desktop.tray_preference = gtk_check_menu_item_new();
	desktop.status = gtk_menu_item_new();
	desktop.pause = gtk_menu_item_new();
	desktop.resume = gtk_menu_item_new();
	desktop.quit = gtk_menu_item_new();
	desktop.quit_window = gtk_menu_item_new();
	desktop.indicator = app_indicator_new("nzbget-test", "nzbget", APP_INDICATOR_CATEGORY_APPLICATION_STATUS);
	GtkWidget *indicator_menu = gtk_menu_new();
	app_indicator_set_menu(desktop.indicator, GTK_MENU(indicator_menu));
	app_indicator_set_status(desktop.indicator, APP_INDICATOR_STATUS_ACTIVE);
	g_signal_connect(desktop.preference, "toggled", G_CALLBACK(set_preference), &desktop);
	g_signal_connect(desktop.tray_preference, "toggled", G_CALLBACK(set_preference), &desktop);

	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(desktop.preference), TRUE);
	g_assert_true(desktop.keep_running);
	g_assert_true(gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(desktop.tray_preference)));
	GKeyFile *settings = g_key_file_new();
	g_assert_true(g_key_file_load_from_file(settings, desktop.settings_path, G_KEY_FILE_NONE, &error));
	g_assert_no_error(error);
	g_assert_true(g_key_file_get_boolean(settings, "Desktop", "KeepRunningInTray", &error));
	g_assert_no_error(error);
	g_key_file_unref(settings);

	desktop.tray_available = TRUE;
	gtk_widget_show(desktop.window);
	g_assert_true(close_window(desktop.window, NULL, &desktop));
	g_assert_false(gtk_widget_get_visible(desktop.window));
	show_window(NULL, &desktop);
	g_assert_true(gtk_widget_get_visible(desktop.window));
	desktop.tray_available = FALSE;
	g_timeout_add(50, close_error_dialog, NULL);
	g_assert_true(close_window(desktop.window, NULL, &desktop));
	g_assert_true(gtk_widget_get_visible(desktop.window));
	desktop.tray_available = TRUE;
	g_assert_true(close_window(desktop.window, NULL, &desktop));
	g_assert_false(gtk_widget_get_visible(desktop.window));
	g_timeout_add(50, close_error_dialog, NULL);
	tray_disappeared(NULL, NULL, &desktop);
	g_assert_true(gtk_widget_get_visible(desktop.window));

	refresh_status(&desktop);
	wait_for_command(&desktop);
	g_assert_cmpstr(gtk_menu_item_get_label(GTK_MENU_ITEM(desktop.status)), ==, "Downloading — 3 MB/s");
	g_object_set_data(G_OBJECT(desktop.pause), "operation", "pause all");
	g_object_set_data(G_OBJECT(desktop.resume), "operation", "resume all");
	tray_action(GTK_MENU_ITEM(desktop.pause), &desktop);
	wait_for_command(&desktop);
	tray_action(GTK_MENU_ITEM(desktop.resume), &desktop);
	wait_for_command(&desktop);
	char *calls = NULL;
	g_assert_true(g_file_get_contents(log, &calls, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(calls, ==, "-L S\n-P D\n-P O\n-P S\n-L S\n-U D\n-U O\n-U S\n-L S\n");
	g_free(calls);

	g_setenv("TEST_FAIL", "-P O", TRUE);
	g_timeout_add(50, close_error_dialog, NULL);
	tray_action(GTK_MENU_ITEM(desktop.pause), &desktop);
	wait_for_command(&desktop);
	g_assert_true(gtk_widget_get_sensitive(desktop.pause));
	g_assert_true(g_file_get_contents(log, &calls, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(g_str_has_suffix(calls, "-P D\n-P O\n"));
	g_free(calls);
	g_unsetenv("TEST_FAIL");

	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(desktop.tray_preference), FALSE);
	g_assert_false(desktop.keep_running);
	g_assert_false(gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(desktop.preference)));
	g_object_set_data(G_OBJECT(desktop.quit), "operation", "quit");
	tray_action(GTK_MENU_ITEM(desktop.quit), &desktop);
	wait_for_command(&desktop);
	g_object_set_data(G_OBJECT(desktop.quit_window), "operation", "quit");
	g_assert_true(close_window(desktop.window, NULL, &desktop));
	wait_for_command(&desktop);
	g_assert_true(g_file_get_contents(log, &calls, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(g_str_has_suffix(calls, "-Q \n-Q \n"));
	g_free(calls);
	gtk_widget_destroy(desktop.window);
	g_object_unref(desktop.indicator);
	g_object_unref(desktop.application);
	g_remove(binary);
	g_remove(log);
	g_remove(desktop.settings_path);
	g_rmdir(dir);
	g_free(desktop.settings_path);
	g_free(binary);
	g_free(config);
	g_free(log);
	g_free(dir);
	return 0;
}
