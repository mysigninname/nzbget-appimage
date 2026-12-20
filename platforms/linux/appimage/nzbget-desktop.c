#include <gtk/gtk.h>
#include <string.h>
#include <webkit2/webkit2.h>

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

	GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(window), "NZBGet");
	gtk_window_set_default_size(GTK_WINDOW(window), 1100, 750);
	const char *appdir = g_getenv("APPDIR");
	if (appdir)
	{
		char *icon = g_build_filename(appdir, "nzbget.png", NULL);
		gtk_window_set_icon_from_file(GTK_WINDOW(window), icon, NULL);
		g_free(icon);
	}
	g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), NULL);

	WebKitWebView *view = WEBKIT_WEB_VIEW(webkit_web_view_new());
	g_signal_connect(view, "decide-policy", G_CALLBACK(open_external_link), NULL);
	g_signal_connect(webkit_web_view_get_context(view), "download-started",
	                 G_CALLBACK(download_started), window);
	gtk_container_add(GTK_CONTAINER(window), GTK_WIDGET(view));
	webkit_web_view_load_uri(view, argv[1]);
	gtk_widget_show_all(window);
	gtk_main();
	return 0;
}
