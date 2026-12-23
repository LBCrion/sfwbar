/* This entire file is licensed under GNU General Public License v3.0
 *
 * Copyright 2024- sfwbar maintainers
 */

#include "wintree.h"
#include "gui/taskbaritem.h"
#include "gui/taskbarpopup.h"
#include "gui/taskbarpager.h"
#include "gui/taskbarshell.h"
#include "gui/filter.h"

G_DEFINE_TYPE_WITH_CODE (TaskbarShell, taskbar_shell, TASKBAR_TYPE,
    G_ADD_PRIVATE (TaskbarShell))

enum {
  TASKBAR_SHELL_API = 1,
  TASKBAR_SHELL_FILTER,
  TASKBAR_SHELL_PINS,
};

GEnumValue taskbar_shell_api[] = {
  { TASKBAR_SHELL_API_NONE, "false", "none" },
  { TASKBAR_SHELL_API_DEFAULT, "true", "default" },
  { TASKBAR_SHELL_API_POPUP, "popup", "popup" },
  { TASKBAR_SHELL_API_PAGER, "pager", "pager" },
};

static void taskbar_shell_destroy ( GtkWidget *self )
{
  TaskbarShellPrivate *priv;

  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));

  wintree_listener_remove(self);
  workspace_listener_remove(self);
  g_clear_pointer(&priv->pins, g_ptr_array_unref);
  if(priv->timer_h)
  {
    g_source_remove(priv->timer_h);
    priv->timer_h = 0;
  }
  g_clear_pointer(&priv->css, g_free);
  g_clear_pointer(&priv->style, g_bytes_unref);
  g_clear_pointer(&priv->child, gtk_widget_destroy);
  GTK_WIDGET_CLASS(taskbar_shell_parent_class)->destroy(self);
}

static void taskbar_shell_mirror ( GtkWidget *self, GtkWidget *src )
{
  g_return_if_fail(IS_TASKBAR_SHELL(self));
  g_return_if_fail(IS_TASKBAR_SHELL(src));
  BASE_WIDGET_CLASS(taskbar_shell_parent_class)->mirror(self, src);

  g_object_bind_property(G_OBJECT(src), "tooltips",
      G_OBJECT(self), "tooltips", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "filter",
      G_OBJECT(self), "filter", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "pins",
      G_OBJECT(self), "pins", G_BINDING_SYNC_CREATE);
}

static void taskbar_shell_item_init ( window_t *win, GtkWidget *self )
{
  TaskbarShellPrivate *priv;
  GtkWidget *taskbar;

  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));
  if( (taskbar = priv->get_taskbar(self, win, TRUE)) )
    taskbar_item_new(win, taskbar);
}

static void taskbar_shell_item_invalidate ( window_t *win, GtkWidget *self )
{
  TaskbarShellPrivate *priv;
  GtkWidget *taskbar;

  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));
  if( (taskbar = priv->get_taskbar(self, win, FALSE)) )
  {
    flow_item_invalidate(flow_grid_find_child(taskbar, win));
    flow_item_invalidate(taskbar_get_parent(taskbar));
  }
}

static void taskbar_shell_item_destroy ( window_t *win, GtkWidget *self )
{
  TaskbarShellPrivate *priv;
  GtkWidget *taskbar, *parent;

  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));
  if( (taskbar = priv->get_taskbar(self, win, FALSE)) )
  {
    flow_grid_delete_child(taskbar, win);
    if(!flow_grid_n_children(taskbar, FALSE) && taskbar != self)
      flow_grid_delete_child(self,
          flow_item_get_source(taskbar_get_parent(taskbar)));
    else if( (parent = taskbar_get_parent(taskbar)) )
      flow_item_invalidate(parent);
  }
}

static window_listener_t taskbar_shell_window_listener = {
  .window_new = (void (*)(window_t *, void *))taskbar_shell_item_init,
  .window_invalidate = (void (*)(window_t *, void *))taskbar_shell_item_invalidate,
  .window_destroy = (void (*)(window_t *, void *))taskbar_shell_item_destroy,
};

static void taskbar_shell_ws_invalidate ( workspace_t *ws, GtkWidget *self )
{
  taskbar_shell_invalidate(self);
}

static workspace_listener_t taskbar_shell_workspace_listener = {
  .workspace_invalidate = (void (*)(workspace_t *, void *))taskbar_shell_ws_invalidate,
};

static void taskbar_shell_set_api ( GtkWidget *self, gint id)
{
  TaskbarShellPrivate *priv;
  GtkWidget *(*get_taskbar)(GtkWidget *, window_t *, gboolean);
  GList *iter;

  g_return_if_fail(IS_TASKBAR_SHELL(self));
  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));

  if(id == TASKBAR_SHELL_API_NONE)
    get_taskbar = taskbar_get_taskbar;
  else if(id == TASKBAR_SHELL_API_DEFAULT || id == TASKBAR_SHELL_API_POPUP)
    get_taskbar = taskbar_popup_get_taskbar;
  else if(id == TASKBAR_SHELL_API_PAGER)
    get_taskbar = taskbar_pager_get_taskbar;
  else
    return;

  if(priv->get_taskbar == get_taskbar)
    return;

  for(iter=wintree_get_list(); iter; iter=g_list_next(iter))
    taskbar_shell_item_destroy(iter->data, self);

  priv->get_taskbar = get_taskbar;
  priv->api_id = id;
  
  for(iter=wintree_get_list(); iter; iter=g_list_next(iter))
    taskbar_shell_item_init(iter->data, self);
}

static void taskbar_shell_add_pin ( char *pin, GtkWidget *self )
{
  TaskbarShellPrivate *priv;
  gchar *appid;

  g_return_if_fail(IS_TASKBAR_SHELL(self));
  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));

  if(!wintree_api_check() || !(appid = wintree_pin_add(pin)))
    return;

  if(!g_ptr_array_find_with_equal_func(priv->pins, appid, g_str_equal, NULL))
    g_ptr_array_add(priv->pins, g_strdup(appid));
}

static void taskbar_shell_get_property ( GObject *self, guint id,
    GValue *value, GParamSpec *spec )
{
  TaskbarShellPrivate *priv;

  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));

  switch(id)
  {
    case TASKBAR_SHELL_API:
      g_value_set_enum(value, priv->api_id);
      break;
    case TASKBAR_SHELL_FILTER:
      g_value_set_enum(value, priv->filter);
      break;
    case TASKBAR_SHELL_PINS:
      g_value_set_boxed(value, priv->pins);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID(self, id, spec);
  }
}

static void taskbar_shell_set_property ( GObject *self, guint id,
    const GValue *value, GParamSpec *spec )
{
  TaskbarShellPrivate *priv;

  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));
  switch(id)
  {
    case TASKBAR_SHELL_API:
      taskbar_shell_set_api(GTK_WIDGET(self), g_value_get_enum(value));
      break;
    case TASKBAR_SHELL_FILTER:
      priv->filter |= g_value_get_enum(value);
      break;
    case TASKBAR_SHELL_PINS:
      g_ptr_array_foreach(g_value_get_boxed(value),
          (GFunc)taskbar_shell_add_pin, self);
      taskbar_shell_invalidate(GTK_WIDGET(self));
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID(self, id, spec);
  }
}

static void taskbar_shell_class_init ( TaskbarShellClass *kclass )
{
  GTK_WIDGET_CLASS(kclass)->destroy = taskbar_shell_destroy;
  BASE_WIDGET_CLASS(kclass)->mirror = taskbar_shell_mirror;
  G_OBJECT_CLASS(kclass)->get_property = taskbar_shell_get_property;
  G_OBJECT_CLASS(kclass)->set_property = taskbar_shell_set_property;

  g_object_class_install_property(G_OBJECT_CLASS(kclass), TASKBAR_SHELL_API,
      g_param_spec_enum("group", "group", "sfwbar_config",
        g_enum_register_static("taskbar_shell_api", taskbar_shell_api),
        TASKBAR_SHELL_API_NONE, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), TASKBAR_SHELL_FILTER,
      g_param_spec_enum("filter", "filter", "sfwbar_config", filter_type_get(),
        0, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), TASKBAR_SHELL_PINS,
      g_param_spec_boxed("pins", "pins", "sfwbar_config", G_TYPE_PTR_ARRAY,
        G_PARAM_READWRITE));
}

static void taskbar_shell_init ( TaskbarShell *self )
{
  TaskbarShellPrivate *priv;

  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));
  priv->get_taskbar = taskbar_get_taskbar;
  priv->timer_h = g_timeout_add(100, (GSourceFunc)flow_grid_update, self);
  priv->title_width = -1;
  priv->pins = g_ptr_array_new();
  g_object_set(G_OBJECT(self), "store",
      vm_store_new(base_widget_get_store(GTK_WIDGET(self)), FALSE), NULL);
  priv->child = GTK_WIDGET(g_object_new(TASKBAR_TYPE, NULL));
  vm_store_widget_insert(base_widget_get_store(GTK_WIDGET(self)), "group",
      priv->child);
  wintree_listener_register(&taskbar_shell_window_listener, self);
  workspace_listener_register(&taskbar_shell_workspace_listener, self);
}

void taskbar_shell_init_child ( GtkWidget *self, GtkWidget *child )
{
  TaskbarShellPrivate *priv;

  g_return_if_fail(IS_TASKBAR_SHELL(self));
  g_return_if_fail(IS_FLOW_GRID(child));
  priv = taskbar_shell_get_instance_private(TASKBAR_SHELL(self));

  g_object_bind_property(G_OBJECT(priv->child), "cols",
      G_OBJECT(child), "cols", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(priv->child), "rows",
      G_OBJECT(child), "rows", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(priv->child), "sort",
      G_OBJECT(child), "sort", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(priv->child), "labels",
      G_OBJECT(child), "labels", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(priv->child), "icons",
      G_OBJECT(child), "icons", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(priv->child), "preview",
      G_OBJECT(child), "preview", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(priv->child), "tooltips",
      G_OBJECT(child), "tooltips", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(priv->child), "title_width",
      G_OBJECT(child), "title_width", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(priv->child), "style",
      G_OBJECT(child), "style", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(priv->child), "css",
      G_OBJECT(child), "css", G_BINDING_SYNC_CREATE);
}

void taskbar_shell_invalidate ( GtkWidget *self )
{
  GList *iter;

  for(iter=wintree_get_list(); iter; iter=g_list_next(iter))
    taskbar_shell_item_invalidate(iter->data, self);
}
