#include <gtk/gtk.h>
#include <libayatana-appindicator/app-indicator.h>
#include <string.h>
#include <webkit2/webkit2.h>

typedef struct
{
	GtkApplication *application;
	GtkWidget *window;
	GtkWidget *preference;
	GtkWidget *tray_preference;
	GtkWidget *tray_warning;
	GtkWidget *status;
	GtkWidget *pause;
	GtkWidget *resume;
	GtkWidget *quit;
	GtkWidget *quit_window;
	AppIndicator *indicator;
	char *settings_path;
	gboolean keep_running;
	gboolean tray_available;
	gboolean busy;
	gboolean status_pending;
	guint watcher;
	guint timer;
} Desktop;

typedef struct
{
	Desktop *desktop;
	const char *operation;
	unsigned int step;
} Command;

static void tray_action(GtkMenuItem *item, gpointer data);

static void
show_message(Desktop *desktop, GtkMessageType type, const char *message)
{
	GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(desktop->window),
		GTK_DIALOG_MODAL, type, GTK_BUTTONS_CLOSE, "%s", message);
	gtk_window_present(GTK_WINDOW(dialog));
	gtk_dialog_run(GTK_DIALOG(dialog));
	gtk_widget_destroy(dialog);
}

static void
show_window(GtkMenuItem *item, gpointer data)
{
	(void)item;
	Desktop *desktop = data;
	gtk_widget_show(desktop->window);
	gtk_window_present(GTK_WINDOW(desktop->window));
}

static void
set_preference(GtkCheckMenuItem *item, gpointer data)
{
	Desktop *desktop = data;
	gboolean value = gtk_check_menu_item_get_active(item);
	if (value == desktop->keep_running)
		return;

	GKeyFile *settings = g_key_file_new();
	GError *error = NULL;
	if (!g_key_file_load_from_file(settings, desktop->settings_path, G_KEY_FILE_KEEP_COMMENTS, &error))
	{
		if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
			goto failed;
		g_clear_error(&error);
	}
	g_key_file_set_boolean(settings, "Desktop", "KeepRunningInTray", value);
	if (!g_key_file_save_to_file(settings, desktop->settings_path, &error))
		goto failed;
	desktop->keep_running = value;
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(desktop->preference), value);
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(desktop->tray_preference), value);
	g_key_file_unref(settings);
	return;

failed:
	{
		char *message = g_strdup_printf("Could not save desktop setting: %s", error->message);
		gtk_check_menu_item_set_active(item, desktop->keep_running);
		show_message(desktop, GTK_MESSAGE_ERROR, message);
		g_free(message);
		g_error_free(error);
		g_key_file_unref(settings);
	}
}

static gboolean
close_window(GtkWidget *widget, GdkEvent *event, gpointer data)
{
	(void)event;
	Desktop *desktop = data;
	if (desktop->keep_running)
	{
		if (desktop->tray_available)
			gtk_widget_hide(widget);
		else
			show_message(desktop, GTK_MESSAGE_WARNING,
				"No system tray is available. The window will remain open; "
				"enable AppIndicator support or turn off the close-to-tray option.");
		return TRUE;
	}
	if (desktop->busy)
		show_message(desktop, GTK_MESSAGE_INFO, "Please wait for the current NZBGet action to finish.");
	else
		tray_action(GTK_MENU_ITEM(desktop->quit_window), desktop);
	return TRUE;
}

static void
tray_appeared(GDBusConnection *connection, const char *name, const char *owner, gpointer data)
{
	(void)connection;
	(void)name;
	(void)owner;
	Desktop *desktop = data;
	desktop->tray_available = TRUE;
	if (desktop->tray_warning) gtk_widget_hide(desktop->tray_warning);
}

static void
tray_disappeared(GDBusConnection *connection, const char *name, gpointer data)
{
	(void)connection;
	(void)name;
	Desktop *desktop = data;
	desktop->tray_available = FALSE;
	if (desktop->tray_warning) gtk_widget_show(desktop->tray_warning);
	if (desktop->window && !gtk_widget_get_visible(desktop->window))
	{
		show_window(NULL, desktop);
		show_message(desktop, GTK_MESSAGE_WARNING,
			"The system tray is unavailable, so the NZBGet window has been restored.");
	}
}

static const char *
status_value(const char *output, const char *name)
{
	const char *line = output;
	size_t length = strlen(name);
	while (line && *line)
	{
		if (g_str_has_prefix(line, name) && line[length] == ' ')
			return line + length + 1;
		line = strchr(line, '\n');
		if (line) line++;
	}
	return NULL;
}

static char *
status_field(const char *output, const char *name)
{
	const char *value = status_value(output, name);
	if (!value) return NULL;
	const char *end = strchr(value, '\n');
	return end ? g_strndup(value, (gsize)(end - value)) : g_strdup(value);
}

static void run_command(Command *command);
static gboolean refresh_status(gpointer data);

static void
command_finished(GObject *source, GAsyncResult *result, gpointer data)
{
	Command *command = data;
	Desktop *desktop = command->desktop;
	GSubprocess *process = G_SUBPROCESS(source);
	GError *error = NULL;
	char *out = NULL, *err = NULL;
	gboolean success = g_subprocess_communicate_utf8_finish(process, result, &out, &err, &error)
		&& g_subprocess_get_successful(process);
	if (!strcmp(command->operation, "status"))
	{
		desktop->status_pending = FALSE;
		char *state = success ? status_field(out, "Server state:") : NULL;
		char *speed = success ? status_field(out, "Current download rate:") : NULL;
		char *label = state && speed ? g_strdup_printf("%s — %s", state, speed)
			: g_strdup("Status unavailable");
		gtk_menu_item_set_label(GTK_MENU_ITEM(desktop->status), label);
		app_indicator_set_title(desktop->indicator, label);
		g_free(label);
		g_free(state);
		g_free(speed);
	}
	else if (!success)
	{
		char *message = g_strdup_printf("NZBGet could not complete %s%s%s%s",
			command->operation, command->step ? " (some actions may already have completed)" : "",
			error || (err && *err) || (out && *out) ? ": " : ".",
			error ? error->message : err && *err ? err : out && *out ? out : "");
		desktop->busy = FALSE;
		gtk_widget_set_sensitive(desktop->pause, TRUE);
		gtk_widget_set_sensitive(desktop->resume, TRUE);
		gtk_widget_set_sensitive(desktop->quit, TRUE);
		gtk_widget_set_sensitive(desktop->quit_window, TRUE);
		show_window(NULL, desktop);
		if (!strcmp(command->operation, "quit"))
		{
			GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(desktop->window),
				GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_NONE,
				"%s\n\nClose the desktop anyway?", message);
			gtk_dialog_add_buttons(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL,
			                       "_Close anyway", GTK_RESPONSE_ACCEPT, NULL);
			int response = gtk_dialog_run(GTK_DIALOG(dialog));
			gtk_widget_destroy(dialog);
			if (response == GTK_RESPONSE_ACCEPT)
				g_application_quit(G_APPLICATION(desktop->application));
		}
		else
			show_message(desktop, GTK_MESSAGE_ERROR, message);
		g_free(message);
	}
	else if (!strcmp(command->operation, "quit"))
	{
		desktop->busy = FALSE;
		g_application_quit(G_APPLICATION(desktop->application));
	}
	else if (++command->step < 3)
	{
		g_clear_error(&error);
		g_free(out);
		g_free(err);
		run_command(command);
		return;
	}
	else
	{
		desktop->busy = FALSE;
		gtk_widget_set_sensitive(desktop->pause, TRUE);
		gtk_widget_set_sensitive(desktop->resume, TRUE);
		gtk_widget_set_sensitive(desktop->quit, TRUE);
		gtk_widget_set_sensitive(desktop->quit_window, TRUE);
		refresh_status(desktop);
	}
	g_clear_error(&error);
	g_free(out);
	g_free(err);
	g_free(command);
}

static void
run_command(Command *command)
{
	static const char *areas[] = { "D", "O", "S" };
	const char *binary = g_getenv("NZBGET_DESKTOP_BINARY");
	const char *config = g_getenv("NZBGET_DESKTOP_CONFIG");
	const char *flag = !strcmp(command->operation, "status") ? "-L"
		: !strcmp(command->operation, "quit") ? "-Q"
		: !strcmp(command->operation, "pause all") ? "-P" : "-U";
	const char *area = !strcmp(command->operation, "status") ? "S"
		: !strcmp(command->operation, "quit") ? NULL : areas[command->step];
	const char *args[] = { binary, "-c", config, flag, area, NULL };
	GError *error = NULL;
	GSubprocess *process = g_subprocess_newv(args,
		G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, &error);
	if (!process)
	{
		Desktop *desktop = command->desktop;
		if (!strcmp(command->operation, "status"))
		{
			desktop->status_pending = FALSE;
			gtk_menu_item_set_label(GTK_MENU_ITEM(desktop->status), "Status unavailable");
			g_warning("Could not query NZBGet status: %s", error->message);
		}
		else
		{
			desktop->busy = FALSE;
			gtk_widget_set_sensitive(desktop->pause, TRUE);
			gtk_widget_set_sensitive(desktop->resume, TRUE);
			gtk_widget_set_sensitive(desktop->quit, TRUE);
			gtk_widget_set_sensitive(desktop->quit_window, TRUE);
			show_window(NULL, desktop);
			show_message(desktop, GTK_MESSAGE_ERROR, error->message);
		}
		g_error_free(error);
		g_free(command);
		return;
	}
	g_subprocess_communicate_utf8_async(process, NULL, NULL, command_finished, command);
	g_object_unref(process);
}

static gboolean
refresh_status(gpointer data)
{
	Desktop *desktop = data;
	if (!desktop->status_pending && !desktop->busy)
	{
		desktop->status_pending = TRUE;
		Command *command = g_new0(Command, 1);
		command->desktop = desktop;
		command->operation = "status";
		run_command(command);
	}
	return G_SOURCE_CONTINUE;
}

static void
tray_action(GtkMenuItem *item, gpointer data)
{
	Desktop *desktop = data;
	if (desktop->busy) return;
	desktop->busy = TRUE;
	gtk_widget_set_sensitive(desktop->pause, FALSE);
	gtk_widget_set_sensitive(desktop->resume, FALSE);
	gtk_widget_set_sensitive(desktop->quit, FALSE);
	gtk_widget_set_sensitive(desktop->quit_window, FALSE);
	Command *command = g_new0(Command, 1);
	command->desktop = desktop;
	command->operation = g_object_get_data(G_OBJECT(item), "operation");
	run_command(command);
}

static GtkWidget *
menu_action(GtkWidget *menu, const char *label, const char *operation, Desktop *desktop)
{
	GtkWidget *item = gtk_menu_item_new_with_label(label);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
	if (operation)
	{
		g_object_set_data(G_OBJECT(item), "operation", (gpointer)operation);
		g_signal_connect(item, "activate", G_CALLBACK(tray_action), desktop);
	}
	return item;
}

static gboolean
open_external_link(WebKitWebView *view, WebKitPolicyDecision *decision,
                   WebKitPolicyDecisionType type, gpointer data)
{
	(void)view;
	(void)data;
	if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION &&
	    type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION)
		return FALSE;

	WebKitNavigationAction *action = webkit_navigation_policy_decision_get_navigation_action(
		WEBKIT_NAVIGATION_POLICY_DECISION(decision));
	const char *uri = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
	if (!uri)
		return FALSE;

	GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
	const char *scheme = parsed ? g_uri_get_scheme(parsed) : NULL;
	const char *host = parsed ? g_uri_get_host(parsed) : NULL;
	gboolean local = scheme && host &&
		(!g_ascii_strcasecmp(scheme, "http") || !g_ascii_strcasecmp(scheme, "https")) &&
		(!g_ascii_strcasecmp(host, "localhost") || !strcmp(host, "127.0.0.1") ||
		 !strcmp(host, "::1"));

	if (!local || type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION)
	{
		webkit_policy_decision_ignore(decision);
		if (scheme && (!g_ascii_strcasecmp(scheme, "http") || !g_ascii_strcasecmp(scheme, "https")))
		{
			GError *error = NULL;
			char **env = g_get_environ();
			env = g_environ_unsetenv(env, "LD_LIBRARY_PATH");
			env = g_environ_unsetenv(env, "GSETTINGS_SCHEMA_DIR");
			env = g_environ_unsetenv(env, "GDK_PIXBUF_MODULE_FILE");
			env = g_environ_unsetenv(env, "APPDIR");
			env = g_environ_unsetenv(env, "SHARUN_DIR");
			char *args[] = { "xdg-open", (char *)uri, NULL };
			if (!g_spawn_async(NULL, args, env, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &error))
			{
				g_warning("Could not open link: %s", error->message);
				g_error_free(error);
			}
			g_strfreev(env);
		}
		if (parsed) g_uri_unref(parsed);
		return TRUE;
	}
	if (parsed) g_uri_unref(parsed);
	return FALSE;
}

static gboolean
choose_download_destination(WebKitDownload *download, const char *suggested_filename, gpointer data)
{
	GtkWidget *dialog = gtk_file_chooser_dialog_new(
		"Save download", GTK_WINDOW(data), GTK_FILE_CHOOSER_ACTION_SAVE,
		"_Cancel", GTK_RESPONSE_CANCEL, "_Save", GTK_RESPONSE_ACCEPT, NULL);
	gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dialog), TRUE);
	char *name = g_path_get_basename(suggested_filename ? suggested_filename : "download");
	gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), name);
	g_free(name);
	if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
	{
		char *filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
		char *uri = g_filename_to_uri(filename, NULL, NULL);
		webkit_download_set_allow_overwrite(download, TRUE);
		webkit_download_set_destination(download, uri);
		g_free(uri);
		g_free(filename);
	}
	else
	{
		webkit_download_cancel(download);
	}
	gtk_widget_destroy(dialog);
	return TRUE;
}

static void
download_started(WebKitWebContext *context, WebKitDownload *download, gpointer window)
{
	(void)context;
	g_signal_connect(download, "decide-destination", G_CALLBACK(choose_download_destination), window);
}

static void
activate_desktop(GtkApplication *application, gpointer data)
{
	Desktop *desktop = data;
	if (desktop->window)
	{
		show_window(NULL, desktop);
		return;
	}

	desktop->window = gtk_application_window_new(application);
	GtkWidget *window = desktop->window;
	gtk_window_set_title(GTK_WINDOW(window), "NZBGet");
	gtk_window_set_default_size(GTK_WINDOW(window), 1100, 750);
	const char *appdir = g_getenv("APPDIR");
	if (appdir)
	{
		char *icon = g_build_filename(appdir, "nzbget.png", NULL);
		gtk_window_set_icon_from_file(GTK_WINDOW(window), icon, NULL);
		g_free(icon);
	}
	g_signal_connect(window, "delete-event", G_CALLBACK(close_window), desktop);

	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *menubar = gtk_menu_bar_new();
	GtkWidget *options_item = gtk_menu_item_new_with_label("Options");
	GtkWidget *options_menu = gtk_menu_new();
	gtk_menu_item_set_submenu(GTK_MENU_ITEM(options_item), options_menu);
	gtk_menu_shell_append(GTK_MENU_SHELL(menubar), options_item);
	desktop->preference = gtk_check_menu_item_new_with_label("Keep running in tray when the window closes");
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(desktop->preference), desktop->keep_running);
	gtk_menu_shell_append(GTK_MENU_SHELL(options_menu), desktop->preference);
	g_signal_connect(desktop->preference, "toggled", G_CALLBACK(set_preference), desktop);
	gtk_menu_shell_append(GTK_MENU_SHELL(options_menu), gtk_separator_menu_item_new());
	desktop->quit_window = menu_action(options_menu, "Quit NZBGet", "quit", desktop);

	WebKitWebView *view = WEBKIT_WEB_VIEW(webkit_web_view_new());
	g_signal_connect(view, "decide-policy", G_CALLBACK(open_external_link), NULL);
	g_signal_connect(webkit_web_view_get_context(view), "download-started",
	                 G_CALLBACK(download_started), window);
	gtk_box_pack_start(GTK_BOX(box), menubar, FALSE, FALSE, 0);
	desktop->tray_warning = gtk_info_bar_new();
	gtk_info_bar_set_message_type(GTK_INFO_BAR(desktop->tray_warning), GTK_MESSAGE_WARNING);
	GtkWidget *warning_text = gtk_label_new(
		"No supported system tray detected. Enable AppIndicator support to use the tray.");
	gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(desktop->tray_warning))),
	                  warning_text);
	gtk_widget_show(warning_text);
	gtk_box_pack_start(GTK_BOX(box), desktop->tray_warning, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), GTK_WIDGET(view), TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(window), box);
	webkit_web_view_load_uri(view, g_object_get_data(G_OBJECT(application), "url"));

	GtkWidget *menu = gtk_menu_new();
	GtkWidget *open = menu_action(menu, "Open NZBGet", NULL, desktop);
	g_signal_connect(open, "activate", G_CALLBACK(show_window), desktop);
	desktop->status = menu_action(menu, "Checking status…", NULL, desktop);
	gtk_widget_set_sensitive(desktop->status, FALSE);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
	desktop->resume = menu_action(menu, "Start all", "resume all", desktop);
	desktop->pause = menu_action(menu, "Stop all", "pause all", desktop);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
	desktop->tray_preference = gtk_check_menu_item_new_with_label("Keep running when window closes");
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(desktop->tray_preference), desktop->keep_running);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), desktop->tray_preference);
	g_signal_connect(desktop->tray_preference, "toggled", G_CALLBACK(set_preference), desktop);
	desktop->quit = menu_action(menu, "Quit", "quit", desktop);
	gtk_widget_show_all(menu);

	desktop->indicator = app_indicator_new("nzbget-desktop", "nzbget", APP_INDICATOR_CATEGORY_APPLICATION_STATUS);
	if (appdir)
		app_indicator_set_icon_theme_path(desktop->indicator, appdir);
	app_indicator_set_menu(desktop->indicator, GTK_MENU(menu));
	app_indicator_set_secondary_activate_target(desktop->indicator, open);
	app_indicator_set_status(desktop->indicator, APP_INDICATOR_STATUS_ACTIVE);
	desktop->watcher = g_bus_watch_name(G_BUS_TYPE_SESSION, "org.kde.StatusNotifierWatcher",
		G_BUS_NAME_WATCHER_FLAGS_NONE, tray_appeared, tray_disappeared, desktop, NULL);
	gtk_widget_show_all(window);
	refresh_status(desktop);
	desktop->timer = g_timeout_add_seconds(10, refresh_status, desktop);
}

int
main(int argc, char **argv)
{
	if (!gtk_init_check(&argc, &argv))
	{
		g_printerr("NZBGet desktop requires a graphical display.\n");
		return 1;
	}
	if (argc == 3 && !strcmp(argv[1], "--error"))
	{
		GtkWidget *dialog = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
			GTK_BUTTONS_CLOSE, "%s", argv[2]);
		gtk_dialog_run(GTK_DIALOG(dialog));
		gtk_widget_destroy(dialog);
		return 1;
	}
	if (argc != 2)
	{
		g_printerr("Usage: nzbget-desktop URL\n");
		return 1;
	}
	const char *binary = g_getenv("NZBGET_DESKTOP_BINARY");
	const char *config = g_getenv("NZBGET_DESKTOP_CONFIG");
	if (!binary || !*binary || !config || !*config)
	{
		g_printerr("NZBGet desktop must be started by the AppImage launcher.\n");
		return 1;
	}

	Desktop desktop = {0};
	char *config_dir = g_path_get_dirname(config);
	desktop.settings_path = g_build_filename(config_dir, "desktop.ini", NULL);
	g_free(config_dir);
	GKeyFile *settings = g_key_file_new();
	GError *error = NULL;
	if (g_key_file_load_from_file(settings, desktop.settings_path, G_KEY_FILE_NONE, &error))
	{
		desktop.keep_running = g_key_file_get_boolean(settings, "Desktop", "KeepRunningInTray", &error);
		if (error && (g_error_matches(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_KEY_NOT_FOUND) ||
		              g_error_matches(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_GROUP_NOT_FOUND)))
			g_clear_error(&error);
	}
	else if (g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
		g_clear_error(&error);
	g_key_file_unref(settings);
	if (error)
	{
		char *message = g_strdup_printf("Could not read desktop settings: %s", error->message);
		GtkWidget *dialog = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
			GTK_BUTTONS_CLOSE, "%s", message);
		gtk_dialog_run(GTK_DIALOG(dialog));
		gtk_widget_destroy(dialog);
		g_printerr("%s\n", message);
		g_free(message);
		g_error_free(error);
		g_free(desktop.settings_path);
		return 1;
	}
	desktop.application = gtk_application_new("com.nzbget.appimage", G_APPLICATION_FLAGS_NONE);
	g_object_set_data_full(G_OBJECT(desktop.application), "url", g_strdup(argv[1]), g_free);
	g_signal_connect(desktop.application, "activate", G_CALLBACK(activate_desktop), &desktop);
	char *app_argv[] = { argv[0], NULL };
	int status = g_application_run(G_APPLICATION(desktop.application), 1, app_argv);
	if (desktop.timer) g_source_remove(desktop.timer);
	if (desktop.watcher) g_bus_unwatch_name(desktop.watcher);
	if (desktop.indicator) g_object_unref(desktop.indicator);
	g_object_unref(desktop.application);
	g_free(desktop.settings_path);
	return status;
}
