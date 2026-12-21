/* This entire file is licensed under GNU General Public License v3.0
 *
 * Copyright 2022- sfwbar maintainers
 */

#include "trigger.h"
#include "module.h"
#include "meson.h"
#include "scanner.h"
#include "gui/basewidget.h"
#include "gui/bar.h"
#include "gui/css.h"
#include "gui/grid.h"
#include "util/string.h"


G_DEFINE_TYPE_WITH_CODE (BaseWidget, base_widget, GTK_TYPE_EVENT_BOX,
    G_ADD_PRIVATE (BaseWidget))

enum {
  BASE_WIDGET_STORE = 1,
  BASE_WIDGET_ID,
  BASE_WIDGET_LOCAL,
  BASE_WIDGET_USER_STATE,
  BASE_WIDGET_TOOLTIP,
  BASE_WIDGET_VALUE,
  BASE_WIDGET_STYLE,
  BASE_WIDGET_CSS,
  BASE_WIDGET_LOC,
  BASE_WIDGET_TRIGGER,
  BASE_WIDGET_INTERVAL,
  BASE_WIDGET_ACTION,
  BASE_WIDGET_CLASS,
  BASE_WIDGET_HEXPAND,
  BASE_WIDGET_VEXPAND,
  BASE_WIDGET_VALIGN,
  BASE_WIDGET_HALIGN,
  BASE_WIDGET_DIRECTION,
  BASE_WIDGET_WANCHOR,
  BASE_WIDGET_MANCHOR,
  BASE_WIDGET_MAXWIDTH,
  BASE_WIDGET_MAXHEIGHT,
  BASE_WIDGET_BEFFECT,
  BASE_WIDGET_DISABLE,
};

GEnumValue tristate_defs[] = {
  { TRISTATE_UNINIT, "default", "default" },
  { TRISTATE_TRUE, "true", "true" },
  { TRISTATE_FALSE, "false", "false" },
  { 0, NULL, NULL },
};

static GEnumValue align_defs [] = {
  {GTK_ALIGN_FILL, "fill", "fill"},
  {GTK_ALIGN_START, "start", "start"},
  {GTK_ALIGN_END, "end", "end"},
  {GTK_ALIGN_CENTER, "center", "center"},
  {GTK_ALIGN_BASELINE, "baseline", "baseline"},
  {G_MAXINT, "unset", "unset"},
  {0, NULL, NULL}};

static GEnumValue dir_defs [] = {
  {GTK_POS_TOP, "top", "top"},
  {GTK_POS_BOTTOM, "bottom", "bottom"},
  {GTK_POS_LEFT, "left", "left"},
  {GTK_POS_RIGHT, "right", "right"},
  {G_MAXINT, "unset", "unset"},
  {0, NULL, NULL}};

static GEnumValue anchor_defs [] = {
  {GDK_GRAVITY_NORTH_WEST,"Northwest","Northwest"},
  {GDK_GRAVITY_NORTH,"North","North"},
  {GDK_GRAVITY_NORTH_EAST,"Northeast","Northeast"},
  {GDK_GRAVITY_WEST,"West","West"},
  {GDK_GRAVITY_CENTER,"Center","Center"},
  {GDK_GRAVITY_EAST,"East","East"},
  {GDK_GRAVITY_SOUTH_WEST,"Southwest","Southwest"},
  {GDK_GRAVITY_SOUTH,"South","South"},
  {GDK_GRAVITY_SOUTH_EAST,"Southeast","Southeast"},
  {GDK_GRAVITY_STATIC,"Static","Static"},
  {0, "Default", "Default"},
  {0, NULL, NULL}};

static GEnumValue effect_defs [] = {
  {BACKGROUND_EFFECT_NONE, "none", "none"},
  {BACKGROUND_EFFECT_BLUR, "blur", "blue"},
  {0, "unset", "unset"},
  {0, NULL, NULL}};

static GList *widgets_scan, *widgets_add, *widgets_remove;
static GMutex widget_scan_mutex, base_widget_live_mutex;
static GCond scanner_thread_cond;
static gint64 base_widget_default_id = 0;
static gint64 next_poll = 0;
static GPtrArray *base_widgets;
static GThreadPool *pool;

static base_widget_attachment_t *base_widget_attachment_new ( GBytes *code, gint ev,
    GdkModifierType mods )
{
  base_widget_attachment_t *attach;

  attach = g_malloc0(sizeof(base_widget_attachment_t));
  attach->event = ev;
  attach->mods = mods;
  attach->action = g_bytes_ref(code);

  return attach;
}

static void base_widget_attachment_free ( base_widget_attachment_t *attach )
{
  if(!attach)
    return;

  g_bytes_unref(attach->action);
  g_free(attach);
}

GPtrArray *base_widget_attachment_new_array ( GBytes *code, gint ev,
    GdkModifierType mods )
{
  GPtrArray *array;

  array = g_ptr_array_new_with_free_func(
      (GDestroyNotify)base_widget_attachment_free);
  g_ptr_array_add(array, base_widget_attachment_new(code, ev, mods));

  return array;
}

static gboolean base_widget_is_alive ( GtkWidget *self )
{
  gboolean result;

  g_mutex_lock(&base_widget_live_mutex);
  result = g_ptr_array_find(base_widgets, self, NULL);
  g_mutex_unlock(&base_widget_live_mutex);

  return result;
}

static gboolean base_widget_update_value ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  if(!base_widget_is_alive(self))
    return FALSE;
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  g_mutex_lock(&priv->value->mutex);
  if(BASE_WIDGET_GET_CLASS(self)->update_value)
  {
    BASE_WIDGET_GET_CLASS(self)->update_value(self);
    if(!priv->local_state)
      g_list_foreach(priv->mirror_children,
          (GFunc)BASE_WIDGET_GET_CLASS(self)->update_value, NULL);
  }
  priv->value->invalid = TRUE;
  g_mutex_unlock(&priv->value->mutex);

  return FALSE;
}

static gboolean base_widget_style ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  if(!base_widget_is_alive(self))
    return FALSE;
  priv = base_widget_get_instance_private(
      BASE_WIDGET(base_widget_get_mirror_parent(self)));
  if(!value_is_string(priv->style->cache))
    return FALSE;

  g_mutex_lock(&priv->style->mutex);
  if(g_strcmp0(gtk_widget_get_name(base_widget_get_child(self)),
        value_get_string(priv->style->cache)))
    gtk_widget_set_name(base_widget_get_child(self),
        value_get_string(priv->style->cache));
  if(!priv->local_state)
    g_list_foreach(priv->mirror_children,
        (GFunc)gtk_widget_set_name, value_get_string(priv->style->cache));
  g_mutex_unlock(&priv->style->mutex);
  css_widget_cascade(self, NULL);
  if(!priv->local_state)
    g_list_foreach(priv->mirror_children,
        (GFunc)css_widget_cascade, NULL);

  return FALSE;
}

static void base_widget_eval_finish ( vm_t *vm, gpointer d )
{
  GtkWidget *w;
  GSourceFunc func;

  w = vm_widget_get(vm, NULL);
  func = vm->user_data;

  if(vm_expr_run(vm))
    g_main_context_invoke(NULL, func, w);
}

static void base_widget_eval_async ( GtkWidget *self, expr_cache_t *expr,
    GSourceFunc func )
{
  vm_t *vm;

  if( !(vm = vm_expr_prep(expr)) )
    return;

  vm->user_data = func;
  g_thread_pool_push(pool, vm, NULL);
}

static gboolean base_widget_update ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  g_return_val_if_fail(IS_BASE_WIDGET(self), FALSE);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  g_debug("widget update: %s", priv->id);

  base_widget_eval_async(self, priv->value, (GSourceFunc)base_widget_update_value);
  base_widget_eval_async(self, priv->style, (GSourceFunc)base_widget_style);
  if(priv->local_state)
    g_list_foreach(priv->mirror_children, (GFunc)base_widget_update, NULL);
  return FALSE;
}

gboolean base_widget_trigger_cb ( GtkWidget *self )
{
  scanner_invalidate();
  return base_widget_update(self);
}

static void base_widget_triggers_remove ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;
  gpointer *triggers;
  gsize len, i;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));
  if(!priv->triggers)
    return;
  triggers = g_ptr_array_steal(priv->triggers, &len);
  for(i=0; i<len; i++)
    trigger_remove(triggers[i], (trigger_func_t)base_widget_trigger_cb,
      self);
  g_free(triggers);
}

static void base_widget_destroy ( GtkWidget *self )
{
  BaseWidgetPrivate *priv, *ppriv;

  g_return_if_fail(g_main_context_is_owner(g_main_context_default()));
  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  g_debug("widget destroyed: '%s'", priv->id);
  g_mutex_lock(&base_widget_live_mutex);
  g_ptr_array_remove(base_widgets, self);
  g_mutex_unlock(&base_widget_live_mutex);
  if(priv->triggers)
    base_widget_triggers_remove(self);
  g_clear_pointer(&priv->triggers, g_ptr_array_unref);
  g_idle_remove_by_data(self);
  g_mutex_lock(&widget_scan_mutex);
  widgets_remove = g_list_prepend(widgets_remove, self);
  g_mutex_unlock(&widget_scan_mutex);
  g_source_remove_by_user_data(self);

  if(priv->mirror_parent)
  {
    ppriv = base_widget_get_instance_private(BASE_WIDGET(priv->mirror_parent));
    ppriv->mirror_children = g_list_remove(ppriv->mirror_children, self);
    priv->mirror_parent = NULL;
  }

  vm_store_widget_remove(priv->store, priv->id);
  vm_store_widget_remove(priv->pstore, priv->id);
  g_clear_pointer(&priv->store, vm_store_unref);
  g_clear_pointer(&priv->pstore, vm_store_unref);
  g_clear_pointer(&priv->id, g_free);
  g_clear_pointer(&priv->css, g_free);
  g_clear_pointer(&priv->value, expr_cache_unref);
  g_clear_pointer(&priv->style, expr_cache_unref);
  g_clear_pointer(&priv->tooltip, expr_cache_unref);
  g_clear_pointer(&priv->actions, g_ptr_array_unref);

  GTK_WIDGET_CLASS(base_widget_parent_class)->destroy(self);
}

static void base_widget_size_allocate ( GtkWidget *self, GtkAllocation *alloc )
{
  gint m, n, maxw, maxh;

  g_return_if_fail(IS_BASE_WIDGET(self));

  CSS_PROP_FALLBACK(base_widget_get_child(self), self, "max-width", maxw, 0);
  CSS_PROP_FALLBACK(base_widget_get_child(self), self, "max-height", maxh, 0);
  if(maxw)
  {
    gtk_widget_get_preferred_width(base_widget_get_child(self), &m, &n);
    alloc->width = MAX(m, MIN(maxw, alloc->width));
  }
  if(maxh)
  {
    gtk_widget_get_preferred_height(base_widget_get_child(self), &m, &n);
    alloc->height = MAX(m, MIN(maxh, alloc->height));
  }
  GTK_WIDGET_CLASS(base_widget_parent_class)->size_allocate(self, alloc);
}

static void base_widget_get_pref_width ( GtkWidget *self, gint *m, gint *n )
{
  GtkWidget *child;
  gint maxw;

  *m = 0;
  *n = 0;
  g_return_if_fail(IS_BASE_WIDGET(self));

  child = base_widget_get_child(self);
  if(child && gtk_widget_get_visible(child))
  {
    gtk_widget_get_preferred_width(child, m, n);
    CSS_PROP_FALLBACK(child, self, "max-width", maxw, 0);
    if(maxw)
      *n = MAX(*m, MIN(*n, maxw));
  }
}

static void base_widget_get_pref_height ( GtkWidget *self, gint *m, gint *n )
{
  GtkWidget *child;
  gint maxh;

  *m = 0;
  *n = 0;
  g_return_if_fail(IS_BASE_WIDGET(self));

  child = base_widget_get_child(self);
  if(child && gtk_widget_get_visible(child))
  {
    gtk_widget_get_preferred_height(child, m, n);
    CSS_PROP_FALLBACK(child, self, "max-height", maxh, 0);
    if(maxh)
      *n = MAX(*m, MIN(*n, maxh));
  }
}

GdkModifierType base_widget_get_modifiers ( GtkWidget *self )
{
  GdkModifierType state;

  state = gdk_keymap_get_modifier_state(gdk_keymap_get_for_display(
        gdk_display_get_default())) & gtk_accelerator_get_default_mod_mask();

  g_debug("modifier state: %x", state);
  return state;
}

static gboolean base_widget_attachment_event ( gconstpointer p1, gconstpointer p2 )
{
  const base_widget_attachment_t *a1 = p1;

  return (a1->event == GPOINTER_TO_INT(p2));
}

static gboolean base_widget_attachment_comp ( gconstpointer p1, gconstpointer p2 )
{
  const base_widget_attachment_t *a1 = p1, *a2 = p2;

  return (a1->mods == a2->mods) && (a1->event == a2->event);
}

gboolean base_widget_check_action_slot ( GtkWidget *self, gint event )
{
  BaseWidgetPrivate *priv;

  priv = base_widget_get_instance_private(
      BASE_WIDGET(base_widget_get_mirror_parent(self)));

  return g_ptr_array_find_with_equal_func(priv->actions,
        GINT_TO_POINTER(event), base_widget_attachment_event, NULL);
}

static gboolean base_widget_button_press_event ( GtkWidget *self,
    GdkEventButton *ev )
{
  g_return_val_if_fail(IS_BASE_WIDGET(self), FALSE);

  if(ev->type !=  GDK_2BUTTON_PRESS)
    return FALSE;

  return base_widget_action_exec(self, BASE_WIDGET_ACTION_DOUBLECLICK,
        (GdkEvent *)ev);
}

static gboolean base_widget_button_release_event ( GtkWidget *self,
    GdkEventButton *ev )
{
  GtkAllocation alloc;
  gdouble x, y;

  g_return_val_if_fail(IS_BASE_WIDGET(self), FALSE);

  if(ev->type != GDK_BUTTON_RELEASE || ev->button < 1 || ev->button > 3 )
    return FALSE;

  gdk_event_get_coords((GdkEvent *)ev, &x, &y);
  gtk_widget_get_allocation(self, &alloc);
  if(x<0 || y<0 || x>alloc.width || y>alloc.height)
    return FALSE;

  return base_widget_action_exec(self, ev->button, (GdkEvent *)ev);
}

static gboolean base_widget_scroll_event ( GtkWidget *self,
    GdkEventScroll *ev )
{
  gint slot;

  g_return_val_if_fail(IS_BASE_WIDGET(self), FALSE);

  switch(ev->direction)
  {
    case GDK_SCROLL_UP:
      slot = 4;
      break;
    case GDK_SCROLL_DOWN:
      slot = 5;
      break;
    case GDK_SCROLL_LEFT:
      slot = 6;
      break;
    case GDK_SCROLL_RIGHT:
      slot = 7;
      break;
    default:
      return FALSE;
  }

  return base_widget_action_exec(self, slot, (GdkEvent *)ev);
}

static gboolean base_widget_action_exec_impl ( GtkWidget *self, gint slot,
    GdkEvent *ev )
{
  BaseWidgetPrivate *priv;
  GBytes *action;

  if(!base_widget_check_action_slot(base_widget_get_mirror_parent(self), slot))
    return FALSE;

  priv = base_widget_get_instance_private(BASE_WIDGET(self));
  if( (action = base_widget_get_action(base_widget_get_mirror_parent(self),
          slot, base_widget_get_modifiers(self))) )
    vm_run_action(action, self, (GdkEvent *)ev,
        wintree_from_id(wintree_get_focus()), NULL, priv->store, NULL);

  return !!action;
}

static gboolean base_widget_drag_drop ( GtkWidget *self, GdkDragContext *ctx,
    gint x, gint y, guint time )
{
  GtkWidget *parent;

  if( (parent = base_widget_get_parent(self)) )
      return GTK_WIDGET_GET_CLASS(parent)->drag_drop(parent, ctx, x, y, time);
  return FALSE;
}

static gboolean base_widget_drag_motion( GtkWidget *self, GdkDragContext *ctx,
    gint x, gint y, guint time )
{
  BaseWidgetPrivate *priv;
  GtkWidget *parent;

  g_return_val_if_fail(IS_BASE_WIDGET(self), FALSE);

  if( (parent = base_widget_get_parent(self)) )
    GTK_WIDGET_GET_CLASS(parent)->drag_motion(parent, ctx, x, y, time);

  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  if (priv->is_drag_dest)
    return TRUE;

  priv->is_drag_dest = TRUE;

  if(gtk_drag_get_source_widget(ctx))
    return TRUE;

  if(!priv->drag_enter)
  {
    priv->drag_enter = TRUE;
    bar_drag_ref(gtk_widget_get_ancestor(self, BAR_TYPE));
  }

  base_widget_action_exec(self, 8, NULL);
  return TRUE;
}

static void base_widget_drag_leave (GtkWidget *self,
    GdkDragContext *ctx, guint time )
{
  BaseWidgetPrivate *priv;
  GtkWidget *iter;

  for(iter=self; iter; iter=base_widget_get_parent(iter))
    if(BASE_WIDGET_GET_CLASS(iter)->dnd_leave)
      BASE_WIDGET_GET_CLASS(iter)->dnd_leave(iter, ctx, time);

  priv = base_widget_get_instance_private(BASE_WIDGET(self));
  priv->is_drag_dest = FALSE;

  if(gtk_drag_get_source_widget(ctx))
    return;
  priv->drag_enter = FALSE;
  bar_drag_unref(gtk_widget_get_ancestor(self, BAR_TYPE));
}

static void base_widget_update_list ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;
  gboolean signal = FALSE;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  g_mutex_lock(&widget_scan_mutex);
  if(!priv->interval || (!priv->value->code && !priv->style->code))
    widgets_remove = g_list_prepend(widgets_remove, self);
  else
  {
    widgets_add = g_list_append(widgets_add, self);
    priv->next_poll = next_poll;
    signal = TRUE;
  }
  g_mutex_unlock(&widget_scan_mutex);
  if(signal)
    g_cond_signal(&scanner_thread_cond);
}

static void base_widget_trigger_add ( gchar *trigger, GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  g_ptr_array_add(priv->triggers, (gchar *)trigger_add(trigger,
        (trigger_func_t)base_widget_trigger_cb, self));
}

static void base_widget_set_trigger ( GtkWidget *self, GPtrArray *triggers )
{
  BaseWidgetPrivate *priv;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  base_widget_triggers_remove(self);

  if(priv->mirror_parent && !priv->local_state)
    return;

  if(triggers && priv->triggers)
  {
    priv->interval = 0;
    g_ptr_array_foreach(triggers, (GFunc)base_widget_trigger_add, self);
    base_widget_update_list(self);
  }
}

static void base_widget_set_local_state ( GtkWidget *self, gboolean state )
{
  GtkWidget *parent;
  BaseWidgetPrivate *priv, *ppriv;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  priv->local_state = state;
  parent = base_widget_get_mirror_parent(self);
  ppriv = base_widget_get_instance_private(BASE_WIDGET(parent));

  if(state)
    base_widget_set_trigger(self, ppriv->triggers);
  else
    base_widget_set_trigger(self, NULL);
}

static void base_widget_mirror_impl ( GtkWidget *dest, GtkWidget *src )
{
  BaseWidgetPrivate *spriv, *dpriv;

  spriv = base_widget_get_instance_private(BASE_WIDGET(src));
  dpriv = base_widget_get_instance_private(BASE_WIDGET(dest));

  dpriv->mirror_parent = src;
  if(!g_list_find(spriv->mirror_children, dest))
  {
    spriv->mirror_children = g_list_prepend(spriv->mirror_children, dest);
    dpriv->next_poll = spriv->next_poll;
    base_widget_style(dest);
    base_widget_update_value(dest);
  }

  g_object_bind_property(G_OBJECT(src), "user-state",
      G_OBJECT(dest), "user-state", G_BINDING_BIDIRECTIONAL | G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "interval",
      G_OBJECT(dest), "interval", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "tooltip",
      G_OBJECT(dest), "tooltip", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "action",
      G_OBJECT(dest), "action", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "css",
      G_OBJECT(dest), "css", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "loc",
      G_OBJECT(dest), "loc", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "store",
      G_OBJECT(dest), "store", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "trigger",
      G_OBJECT(dest), "trigger", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "has-tooltip",
      G_OBJECT(dest), "has-tooltip", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "local",
      G_OBJECT(dest), "local", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "class",
      G_OBJECT(dest), "class", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "hexpand",
      G_OBJECT(dest), "hexpand", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "vexpand",
      G_OBJECT(dest), "vexpand", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "halign",
      G_OBJECT(dest), "halign", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "valign",
      G_OBJECT(dest), "valign", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "direction",
      G_OBJECT(dest), "direction", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "value",
      G_OBJECT(dest), "value", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "style",
      G_OBJECT(dest), "style", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "widget-anchor",
      G_OBJECT(dest), "widget-anchor", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "window-anchor",
      G_OBJECT(dest), "window-anchor", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "max-width",
      G_OBJECT(dest), "max-width", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "max-height",
      G_OBJECT(dest), "max-height", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "background-effect",
      G_OBJECT(dest), "background-effect", G_BINDING_SYNC_CREATE);
}

static gboolean base_widget_tooltip_query_trigger ( gpointer self )
{
  gtk_widget_trigger_tooltip_query(self);

  return G_SOURCE_REMOVE;
}

static void base_widget_tooltip_update ( GtkWidget *self )
{
  g_main_context_invoke(NULL, base_widget_tooltip_query_trigger, self);
}

static gboolean base_widget_query_tooltip ( GtkWidget *self, gint x, gint y,
    gboolean kbmode, GtkTooltip *tooltip )
{
  BaseWidgetPrivate *priv;

  g_return_val_if_fail(IS_BASE_WIDGET(self), FALSE);
  if(BASE_WIDGET_GET_CLASS(self)->custom_tooltip)
    return FALSE;
  priv = base_widget_get_instance_private(
      BASE_WIDGET(base_widget_get_mirror_parent(self)));
  gtk_tooltip_set_markup(tooltip, value_get_string(priv->tooltip->cache));
  base_widget_eval_async(self, priv->tooltip,
      (GSourceFunc)base_widget_tooltip_update);

  return !!priv->tooltip->code;
}

static void base_widget_set_tooltip ( GtkWidget *self, GBytes *code )
{
  BaseWidgetPrivate *priv;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  g_bytes_unref(priv->tooltip->code);
  priv->tooltip->code = code? g_bytes_ref(code) : NULL;
  priv->tooltip->widget = self;
  priv->tooltip->invalid = !!code;

  if(!BASE_WIDGET_GET_CLASS(self)->custom_tooltip)
  {
    gtk_widget_set_has_tooltip(self, !!code);
    gtk_widget_trigger_tooltip_query(self);
  }
}

static void base_widget_set_value ( GtkWidget *self, GBytes *code )
{
  BaseWidgetPrivate *priv;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  if(priv->value->code == code)
    return;
  g_bytes_unref(priv->value->code);
  priv->value->code = code? g_bytes_ref(code) : NULL;
  priv->value->widget = self;
  priv->value->invalid = !!code;
  priv->value->always_update = BASE_WIDGET_GET_CLASS(self)->always_update;

  if(!priv->mirror_parent || priv->local_state)
    base_widget_eval_async(self, priv->value,
        (GSourceFunc)base_widget_update_value);

  base_widget_update_list(self);
}

static void base_widget_set_style ( GtkWidget *self, GBytes *code )
{
  BaseWidgetPrivate *priv;

  g_return_if_fail(IS_BASE_WIDGET(self));
  self = base_widget_get_mirror_parent(self);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  if(priv->style->code == code)
    return;
  g_bytes_unref(priv->style->code);
  priv->style->code = code? g_bytes_ref(code) : NULL;
  priv->style->widget = self;
  priv->style->invalid = !!code;
  priv->style->always_update = BASE_WIDGET_GET_CLASS(self)->always_update;

  if(!priv->mirror_parent || priv->local_state)
    base_widget_eval_async(self, priv->style,
        (GSourceFunc)base_widget_style);

  base_widget_update_list(self);
}

static void base_widget_set_rect ( GtkWidget *self, GdkRectangle *rect )
{
  BaseWidgetPrivate *priv;
  GtkWidget *parent;

  g_return_if_fail(IS_BASE_WIDGET(self));
  g_return_if_fail(rect->width>0);
  g_return_if_fail(rect->height>0);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  if(!memcmp(&priv->rect, rect, sizeof(GdkRectangle)))
    return;

  priv->rect = *rect;

  parent = base_widget_get_parent(self);
  if(!parent || !IS_GRID(parent))
    return;

  g_object_ref(self);
  grid_detach(self, parent);
  gtk_container_remove(GTK_CONTAINER(base_widget_get_child(parent)), self);
  if(grid_attach(parent, self))
    g_object_unref(self);
}

static void base_widget_attachments_merge ( GtkWidget *self, GPtrArray *new )
{
  BaseWidgetPrivate *priv;
  base_widget_attachment_t *item;
  guint i, index;

  g_return_if_fail(IS_BASE_WIDGET(self));
  g_return_if_fail(new);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  for(i=0; i < new->len; i++)
  {
    item = g_ptr_array_index(new, i);
    while(g_ptr_array_find_with_equal_func(priv->actions, item,
          base_widget_attachment_comp, &index))
      g_ptr_array_remove_index_fast(priv->actions, index);
    g_ptr_array_add(priv->actions,
        base_widget_attachment_new(item->action, item->event, item->mods));
  }
}

static void base_widget_get_property ( GObject *self, guint id, GValue *value,
    GParamSpec *spec )
{
  BaseWidgetPrivate *priv;

  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  switch(id)
  {
    case BASE_WIDGET_STORE:
      g_value_set_pointer(value, priv->store);
      break;
    case BASE_WIDGET_ID:
      g_value_set_string(value, priv->id);
      break;
    case BASE_WIDGET_LOCAL:
      g_value_set_boolean(value, priv->local_state);
      break;
    case BASE_WIDGET_USER_STATE:
      g_value_set_uint(value, priv->user_state);
      break;
    case BASE_WIDGET_TOOLTIP:
      g_value_set_boxed(value, priv->tooltip->code);
      break;
    case BASE_WIDGET_VALUE:
      g_value_set_boxed(value, priv->value->code);
      break;
    case BASE_WIDGET_STYLE:
      g_value_set_boxed(value, priv->style->code);
      break;
    case BASE_WIDGET_ACTION:
      g_value_set_boxed(value, priv->actions);
      break;
    case BASE_WIDGET_LOC:
      g_value_set_boxed(value, &priv->rect);
      break;
    case BASE_WIDGET_TRIGGER:
      g_value_set_boxed(value, g_ptr_array_ref(priv->triggers));
      break;
    case BASE_WIDGET_INTERVAL:
      g_value_set_int64(value, priv->interval/1000);
      break;
    case BASE_WIDGET_CSS:
      g_value_set_string(value, priv->css);
      break;
    case BASE_WIDGET_CLASS:
      g_value_set_string(value, priv->class);
      break;
    case BASE_WIDGET_HEXPAND:
      g_value_set_enum(value, priv->hexpand);
      break;
    case BASE_WIDGET_VEXPAND:
      g_value_set_enum(value, priv->vexpand);
      break;
    case BASE_WIDGET_HALIGN:
      g_value_set_enum(value, priv->halign);
      break;
    case BASE_WIDGET_VALIGN:
      g_value_set_enum(value, priv->valign);
      break;
    case BASE_WIDGET_DIRECTION:
      g_value_set_enum(value, priv->dir);
      break;
    case BASE_WIDGET_DISABLE:
      g_value_set_boolean(value, priv->disabled);
      break;
    case BASE_WIDGET_WANCHOR:
      g_value_set_enum(value, priv->wanchor);
      break;
    case BASE_WIDGET_MANCHOR:
      g_value_set_enum(value, priv->manchor);
      break;
    case BASE_WIDGET_MAXWIDTH:
      g_value_set_int(value, priv->maxw);
      break;
    case BASE_WIDGET_MAXHEIGHT:
      g_value_set_int(value, priv->maxh);
      break;
    case BASE_WIDGET_BEFFECT:
      g_value_set_enum(value, priv->beffect);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID(self, id, spec);
  }
}

static void base_widget_set_store ( GtkWidget *self, vm_store_t *store )
{
  BaseWidgetPrivate *priv;

  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  if(priv->store == store)
    return;

  vm_store_widget_remove(priv->store, priv->id);
  vm_store_unref(priv->store);
  priv->store = vm_store_ref(store);
  if(!vm_store_widget_insert(priv->store, priv->id, self))
    g_warning("widget id collision: '%s'", priv->id);
}

void base_widget_set_parent ( GtkWidget *self, GtkWidget *parent )
{
  BaseWidgetPrivate *priv;
  vm_store_t *pstore;

  g_return_if_fail(IS_BASE_WIDGET(self));
  g_return_if_fail(IS_BASE_WIDGET(parent));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  g_object_get(G_OBJECT(parent), "store", &pstore, NULL);
  if(priv->pstore == pstore)
    return;

  vm_store_widget_remove(priv->pstore, priv->id);
  vm_store_unref(priv->pstore);
  priv->pstore = vm_store_ref(pstore);
  if(!vm_store_widget_insert(priv->pstore, priv->id, self))
    g_warning("widget id collision: '%s'", priv->id);
}

static void base_widget_set_id ( GtkWidget *self, const gchar *id )
{
  BaseWidgetPrivate *priv;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  vm_store_widget_remove(priv->store, priv->id);
  vm_store_widget_remove(priv->pstore, priv->id);
  g_free(priv->id);
  priv->id = id? g_strdup(id): g_strdup_printf("_w%lld",
      (long long int)base_widget_default_id++);

  if(!vm_store_widget_insert(priv->store, priv->id, self))
    g_warning("widget id collision: '%s'", priv->id);
  if(!vm_store_widget_insert(priv->pstore, priv->id, self))
    g_warning("widget id collision: '%s'", priv->id);
}

static void base_widget_set_property ( GObject *self, guint id,
    const GValue *value, GParamSpec *spec )
{
  BaseWidgetPrivate *priv;

  priv = base_widget_get_instance_private(BASE_WIDGET(self));
  switch(id)
  {
    case BASE_WIDGET_STORE:
      base_widget_set_store(GTK_WIDGET(self), g_value_get_pointer(value));
      break;
    case BASE_WIDGET_ID:
      base_widget_set_id(GTK_WIDGET(self), g_value_get_string(value));
      break;
    case BASE_WIDGET_LOCAL:
      base_widget_set_local_state(GTK_WIDGET(self), g_value_get_boolean(value));
      break;
    case BASE_WIDGET_USER_STATE:
      priv->user_state = g_value_get_uint(value);
      break;
    case BASE_WIDGET_TOOLTIP:
      base_widget_set_tooltip(GTK_WIDGET(self), g_value_get_boxed(value));
      break;
    case BASE_WIDGET_VALUE:
      base_widget_set_value(GTK_WIDGET(self), g_value_get_boxed(value));
      break;
    case BASE_WIDGET_STYLE:
      base_widget_set_style(GTK_WIDGET(self), g_value_get_boxed(value));
      break;
    case BASE_WIDGET_ACTION:
      base_widget_attachments_merge(GTK_WIDGET(self), g_value_get_boxed(value));
      break;
    case BASE_WIDGET_LOC:
      base_widget_set_rect(GTK_WIDGET(self), g_value_get_boxed(value));
      break;
    case BASE_WIDGET_TRIGGER:
      base_widget_set_trigger(GTK_WIDGET(self), g_value_get_boxed(value));
      break;
    case BASE_WIDGET_INTERVAL:
      priv->interval = g_value_get_int64(value)*1000;
      priv->next_poll = next_poll;
      base_widget_update_list(GTK_WIDGET(self));
      break;
    case BASE_WIDGET_CSS:
      if(g_strcmp0(priv->css, g_value_get_string(value)))
      {
        g_clear_pointer(&priv->css, g_free);
        priv->css = g_strdup(g_value_get_string(value));
        if(priv->provider)
          gtk_style_context_remove_provider(gtk_widget_get_style_context(
                GTK_WIDGET(self)), GTK_STYLE_PROVIDER(priv->provider));
        priv->provider = css_widget_apply(
            base_widget_get_child(GTK_WIDGET(self)), priv->css);
      }
      break;
    case BASE_WIDGET_CLASS:
      if(!g_strcmp0(g_value_get_string(value), priv->class))
        break;
      if(priv->class)
        css_set_class(base_widget_get_child(GTK_WIDGET(self)), priv->class,
            FALSE);
      str_assign(&priv->class, g_strdup(g_value_get_string(value)));
      if(priv->class)
        css_set_class(base_widget_get_child(GTK_WIDGET(self)), priv->class,
            TRUE);
      break;
    case BASE_WIDGET_HEXPAND:
      priv->hexpand = g_value_get_enum(value);
      if(priv->hexpand != TRISTATE_UNINIT)
        gtk_widget_set_hexpand(base_widget_get_child(GTK_WIDGET(self)),
            priv->hexpand);
      break;
    case BASE_WIDGET_VEXPAND:
      priv->vexpand = g_value_get_enum(value);
      if(priv->vexpand != TRISTATE_UNINIT)
        gtk_widget_set_vexpand(base_widget_get_child(GTK_WIDGET(self)),
            priv->vexpand);
      break;
    case BASE_WIDGET_HALIGN:
      priv->halign = g_value_get_enum(value);
      if(priv->halign != G_MAXINT)
        gtk_widget_set_halign(base_widget_get_child(GTK_WIDGET(self)), priv->halign);
      break;
    case BASE_WIDGET_VALIGN:
      priv->valign = g_value_get_enum(value);
      if(priv->valign != G_MAXINT)
        gtk_widget_set_valign(base_widget_get_child(GTK_WIDGET(self)),
            priv->valign);
      break;
    case BASE_WIDGET_DIRECTION:
      priv->dir = g_value_get_enum(value);
      if(priv->dir != G_MAXINT)
        base_widget_set_direction(GTK_WIDGET(self), priv->dir);
      break;
    case BASE_WIDGET_DISABLE:
      priv->disabled = g_value_get_boolean(value);
      break;
    case BASE_WIDGET_WANCHOR:
      priv->wanchor = g_value_get_enum(value);
      break;
    case BASE_WIDGET_MANCHOR:
      priv->manchor = g_value_get_enum(value);
      break;
    case BASE_WIDGET_MAXWIDTH:
      priv->maxw = g_value_get_int(value);
      break;
    case BASE_WIDGET_MAXHEIGHT:
      priv->maxh = g_value_get_int(value);
      break;
    case BASE_WIDGET_BEFFECT:
      if( (priv->beffect = g_value_get_enum(value)) )
        background_effect_set(GTK_WIDGET(self), priv->beffect);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID(self, id, spec);
  }
}

static void base_widget_map ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  if(!BASE_WIDGET_GET_CLASS(self)->always_update &&
      BASE_WIDGET_GET_CLASS(self)->update_value)
  {
    g_mutex_lock(&priv->value->mutex);
    BASE_WIDGET_GET_CLASS(self)->update_value(self);
    g_mutex_unlock(&priv->value->mutex);
  }

  GTK_WIDGET_CLASS(base_widget_parent_class)->map(self);
}

static void base_widget_class_init ( BaseWidgetClass *kclass )
{
  GType tristate_enum, align_enum, dir_enum, anchor_enum, effect_enum;
  GtkWidgetClass *widget_class = g_type_class_ref(GTK_TYPE_WIDGET);

  background_effect_init();

  kclass->action_exec = base_widget_action_exec_impl;
  kclass->mirror = base_widget_mirror_impl;

  G_OBJECT_CLASS(kclass)->get_property = base_widget_get_property;
  G_OBJECT_CLASS(kclass)->set_property = base_widget_set_property;

  GTK_WIDGET_CLASS(kclass)->destroy = base_widget_destroy;
  GTK_WIDGET_CLASS(kclass)->size_allocate = base_widget_size_allocate;
  GTK_WIDGET_CLASS(kclass)->get_preferred_width = base_widget_get_pref_width;
  GTK_WIDGET_CLASS(kclass)->get_preferred_height = base_widget_get_pref_height;
  GTK_WIDGET_CLASS(kclass)->button_release_event =
    base_widget_button_release_event;
  GTK_WIDGET_CLASS(kclass)->button_press_event =
    base_widget_button_press_event;
  GTK_WIDGET_CLASS(kclass)->scroll_event = base_widget_scroll_event;
  GTK_WIDGET_CLASS(kclass)->drag_motion = base_widget_drag_motion;
  GTK_WIDGET_CLASS(kclass)->drag_leave = base_widget_drag_leave;
  GTK_WIDGET_CLASS(kclass)->drag_drop = base_widget_drag_drop;
  GTK_WIDGET_CLASS(kclass)->query_tooltip = base_widget_query_tooltip;
  GTK_WIDGET_CLASS(kclass)->map = base_widget_map;

  tristate_enum = g_enum_register_static("tristate", tristate_defs);
  align_enum = g_enum_register_static("alignment", align_defs);
  anchor_enum = g_enum_register_static("anchor", anchor_defs);
  effect_enum = g_enum_register_static("effect", effect_defs);

  dir_enum = g_enum_register_static("direction", dir_defs);
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_STORE,
      g_param_spec_pointer("store", "store", "no_config", G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_ID,
      g_param_spec_string("id", "id", "sfwbar_config", NULL, G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_TOOLTIP,
      g_param_spec_boxed("tooltip", "tooltip", "sfwbar_config", G_TYPE_BYTES,
        G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_VALUE,
      g_param_spec_boxed("value", "value", "sfwbar_config", G_TYPE_BYTES,
        G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_STYLE,
      g_param_spec_boxed("style", "style", "sfwbar_config", G_TYPE_BYTES,
        G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_ACTION,
      g_param_spec_boxed("action", "action", "sfwbar_config:b",
        G_TYPE_PTR_ARRAY, G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_CSS,
      g_param_spec_string("css", "css", "sfwbar_config", NULL,
        G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_LOC,
      g_param_spec_boxed("loc", "loc", "sfwbar_config", GDK_TYPE_RECTANGLE,
        G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_TRIGGER,
      g_param_spec_boxed("trigger", "trigger", "sfwbar_config", G_TYPE_PTR_ARRAY,
        G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_LOCAL,
      g_param_spec_boolean("local", "local", "sfwbar_config", FALSE,
        G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_DISABLE,
      g_param_spec_boolean("disable", "disable", "sfwbar_config", FALSE,
        G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_INTERVAL,
      g_param_spec_int64("interval", "interval", "sfwbar_config",
        0, INT64_MAX, 0, G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_CLASS,
      g_param_spec_string("class", "class", "sfwbar_config", NULL,
        G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass),
      BASE_WIDGET_USER_STATE, g_param_spec_uint("user-state",
        "user-state", "no_config", 0, UINT_MAX, 0, G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_HEXPAND,
      g_param_spec_enum("hexpand", "horizontal expand", "sfwbar_config",
        tristate_enum, TRISTATE_UNINIT, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_VEXPAND,
      g_param_spec_enum("vexpand", "vertical expand", "sfwbar_config",
        tristate_enum, TRISTATE_UNINIT, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_HALIGN,
      g_param_spec_enum("halign", "horizontal alignment", "sfwbar_config",
        align_enum, G_MAXINT, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_VALIGN,
      g_param_spec_enum("valign", "vertical alignment", "sfwbar_config",
        align_enum, G_MAXINT, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_DIRECTION,
      g_param_spec_enum("direction", "widget direction", "sfwbar_config",
        dir_enum, G_MAXINT, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_WANCHOR,
      g_param_spec_enum("widget-anchor", "widget anchor", "sfwbar_config",
        anchor_enum, 0, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_MANCHOR,
      g_param_spec_enum("window-anchor", "window anchor", "sfwbar_config",
        anchor_enum, 0, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_MAXWIDTH,
      g_param_spec_int("max-width", "maximum width", "sfwbar_config",
        0, INT_MAX, 0, G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_MAXHEIGHT,
      g_param_spec_int("max-height", "maximum height", "sfwbar_config",
        0, INT_MAX, 0, G_PARAM_READWRITE));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), BASE_WIDGET_BEFFECT,
      g_param_spec_enum("background-effect", "background effect", "sfwbar_config",
        effect_enum, 0, G_PARAM_READWRITE | G_PARAM_CONSTRUCT));

  gtk_widget_class_install_style_property(widget_class,
    g_param_spec_boolean("hexpand","horizonal expansion","horizontal expansion",
       FALSE, G_PARAM_READABLE));
  gtk_widget_class_install_style_property(widget_class,
    g_param_spec_boolean("vexpand","vertical expansion","vertical expansion",
      FALSE, G_PARAM_READABLE));
  gtk_widget_class_install_style_property(widget_class,
    g_param_spec_boolean("visible","show/hide a widget","show/hide a widget",
      TRUE, G_PARAM_READABLE));
  gtk_widget_class_install_style_property(widget_class,
      g_param_spec_enum("background-effect", "background effect",
        "background_effect", background_effect_enum, BACKGROUND_EFFECT_NONE,
        G_PARAM_READWRITE));
  gtk_widget_class_install_style_property(widget_class,
    g_param_spec_uint("max-width","maximum width","maximum width",
      0,G_MAXUINT,0, G_PARAM_READABLE));
  gtk_widget_class_install_style_property(widget_class,
    g_param_spec_uint("max-height", "maximum height", "maximum height",
      0,G_MAXUINT,0, G_PARAM_READABLE));
  gtk_widget_class_install_style_property( widget_class,
    g_param_spec_enum("widget-anchor", "widget anchor", "popup widget anchor",
      anchor_enum, 0, G_PARAM_READABLE));
  gtk_widget_class_install_style_property( widget_class,
    g_param_spec_enum("window-anchor", "window anchor", "popup window anchor",
      anchor_enum, 0, G_PARAM_READABLE));
  gtk_widget_class_install_style_property( widget_class,
    g_param_spec_enum("halign","horizontal alignment","horizontal alignment",
      align_enum, GTK_ALIGN_FILL, G_PARAM_READABLE));
  gtk_widget_class_install_style_property( widget_class,
    g_param_spec_enum("valign","vertical alignment","vertical alignment",
      align_enum, GTK_ALIGN_FILL, G_PARAM_READABLE));
  gtk_widget_class_install_style_property( widget_class,
    g_param_spec_enum("direction","direction","direction",
      dir_enum, GTK_POS_RIGHT, G_PARAM_READABLE));

  /* these proeprties are shared by Grid and FlowGrid, so declared at base widet level */
  gtk_widget_class_install_style_property(widget_class,
      g_param_spec_boolean("row-homogeneous", "row homogeneous",
        "make all rows within the grid equal height", TRUE, G_PARAM_READABLE));
  gtk_widget_class_install_style_property(widget_class,
      g_param_spec_boolean("column-homogeneous", "column homogeneous",
        "make all columns within the grid equal width", TRUE,
        G_PARAM_READABLE));

  base_widgets = g_ptr_array_new();
}

static void base_widget_init ( BaseWidget *self )
{
  BaseWidgetPrivate *priv;

  g_return_if_fail(IS_BASE_WIDGET(self));

  priv = base_widget_get_instance_private(BASE_WIDGET(self));
  priv->value = expr_cache_new();
  priv->style = expr_cache_new();
  priv->tooltip = expr_cache_new();
  priv->actions = g_ptr_array_new_with_free_func(
      (GDestroyNotify)base_widget_attachment_free);
  priv->triggers = g_ptr_array_new();
  priv->interval = 1000000;
  priv->dir = GTK_POS_RIGHT;
  priv->rect.x = -1;
  priv->rect.y = -1;
  priv->rect.width = 1;
  priv->rect.height = 1;
  priv->hexpand = TRISTATE_UNINIT;
  priv->vexpand = TRISTATE_UNINIT;
  base_widget_set_id(GTK_WIDGET(self), NULL);
  g_mutex_lock(&base_widget_live_mutex);
  g_ptr_array_add(base_widgets, self);
  g_mutex_unlock(&base_widget_live_mutex);

  gtk_widget_add_events(GTK_WIDGET(self),
      GDK_BUTTON_RELEASE_MASK | GDK_SCROLL_MASK);

  if(!gtk_drag_dest_get_target_list(GTK_WIDGET(self)))
    gtk_drag_dest_set(GTK_WIDGET(self), GTK_DEST_DEFAULT_ALL, NULL, 0,
        GDK_ACTION_MOVE);
  gtk_drag_dest_set_track_motion(GTK_WIDGET(self), TRUE);
}

GtkWidget *base_widget_get_child ( GtkWidget *self )
{
  GtkWidget *child;

  g_return_val_if_fail(IS_BASE_WIDGET(self), NULL);
  child = gtk_bin_get_child(GTK_BIN(self));
  while(GTK_IS_VIEWPORT(child) || GTK_IS_SCROLLED_WINDOW(child))
    child = gtk_bin_get_child(GTK_BIN(child));

  return child;
}

GtkWidget *base_widget_from_child ( GtkWidget *widget )
{
  GtkWidget *parent;

  if(!widget)
    return NULL;

  if(IS_BASE_WIDGET(widget))
    return widget;

  if(!(parent = gtk_widget_get_parent(widget)))
    return NULL;

  while(parent && (GTK_IS_VIEWPORT(parent) || GTK_IS_SCROLLED_WINDOW(parent)))
    parent = gtk_widget_get_parent(parent);

  return IS_BASE_WIDGET(parent)? parent : NULL;
}

GtkWidget *base_widget_get_parent ( GtkWidget *self )
{
  GtkWidget *parent;

  if(!self || !(parent = gtk_widget_get_parent(self)) )
    return NULL;

  return gtk_widget_get_ancestor(parent, BASE_WIDGET_TYPE);
}

gboolean base_widget_get_local_state ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  g_return_val_if_fail(IS_BASE_WIDGET(self), FALSE);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  return priv->local_state;
}

void base_widget_set_state ( GtkWidget *self, guint16 mask, gboolean state )
{
  BaseWidgetPrivate *priv;

  g_return_if_fail(IS_BASE_WIDGET(self));
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  g_object_set(G_OBJECT(self), "user-state",
      state? priv->user_state | mask : priv->user_state & ~mask, NULL);
}

vm_store_t *base_widget_get_store ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  if(!self)
    return NULL;

  g_return_val_if_fail(IS_BASE_WIDGET(self), NULL);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  return priv->store;
}

gchar *base_widget_get_id ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  if(!self)
    return NULL;

  g_return_val_if_fail(IS_BASE_WIDGET(self), NULL);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  return priv->id;
}

GBytes *base_widget_get_action ( GtkWidget *self, gint n,
    GdkModifierType mods )
{
  BaseWidgetPrivate *priv;
  base_widget_attachment_t target, *match;
  guint index;

  g_return_val_if_fail(IS_BASE_WIDGET(self), NULL);
  priv = base_widget_get_instance_private(
      BASE_WIDGET(base_widget_get_mirror_parent(self)));

  target.event = n;
  target.mods = mods;
  if(g_ptr_array_find_with_equal_func(priv->actions, &target,
        base_widget_attachment_comp, &index))
  {
    if( (match = g_ptr_array_index(priv->actions, index)) )
    return match->action;
  }

  return NULL;
}

void base_widget_set_direction ( GtkWidget *self, gint dir )
{
  g_return_if_fail(IS_BASE_WIDGET(self));

  if(BASE_WIDGET_GET_CLASS(self)->set_direction)
    BASE_WIDGET_GET_CLASS(self)->set_direction(self, dir);
}

gint base_widget_get_direction ( GtkWidget *self )
{
  gint dir;

  g_return_val_if_fail(IS_BASE_WIDGET(self), GTK_POS_RIGHT);

  g_object_get(G_OBJECT(self), "direction", &dir, NULL);
  if(dir == G_MAXINT)
    gtk_widget_style_get(base_widget_get_child(self), "direction", &dir, NULL);

  return dir;
}

gboolean base_widget_action_exec ( GtkWidget *self, gint slot,
    GdkEvent *ev )
{
  g_return_val_if_fail(IS_BASE_WIDGET(self), FALSE);

  if(!BASE_WIDGET_GET_CLASS(self)->action_exec)
    return FALSE;
  return BASE_WIDGET_GET_CLASS(self)->action_exec(self, slot, ev);
}

value_t base_widget_get_value ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  g_return_val_if_fail(IS_BASE_WIDGET(self), value_na);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));
  if(!priv->local_state)
    priv = base_widget_get_instance_private(
        BASE_WIDGET(base_widget_get_mirror_parent(self)));

  return priv->value->cache;
}

guint16 base_widget_state_build ( GtkWidget *self, window_t *win )
{
  BaseWidgetPrivate *priv;
  guint16 state = 0;

  if(win)
  {
    state = win->state;
    if(wintree_is_focused(win->uid))
      state |= WS_FOCUSED;
  }

  if(self && IS_BASE_WIDGET(self))
  {
    priv = base_widget_get_instance_private(BASE_WIDGET(self));
    if(!priv->local_state && priv->mirror_parent)
      priv = base_widget_get_instance_private(
          BASE_WIDGET(base_widget_get_mirror_parent(self)));
    state |= priv->user_state;
  }

  return state;
}

GtkWidget *base_widget_mirror ( GtkWidget *src )
{
  GtkWidget *dest;

  g_return_val_if_fail(IS_BASE_WIDGET(src), NULL);
  dest = GTK_WIDGET(g_object_new(G_TYPE_FROM_INSTANCE(src), NULL));
  BASE_WIDGET_GET_CLASS(src)->mirror(dest, src);

  return dest;
}

GList *base_widget_get_mirror_children ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  g_return_val_if_fail(IS_BASE_WIDGET(self), NULL);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  return priv->mirror_children;
}

GtkWidget *base_widget_get_mirror_parent ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;

  g_return_val_if_fail(IS_BASE_WIDGET(self), NULL);
  priv = base_widget_get_instance_private(BASE_WIDGET(self));

  if(priv->mirror_parent)
    return priv->mirror_parent;
  else
    return self;
}

gpointer base_widget_scanner_thread ( GMainContext *gmc )
{
  BaseWidgetPrivate *priv;
  GList *iter;
  gint64 timer, ctime;

  pool = g_thread_pool_new((GFunc)base_widget_eval_finish, NULL, 1, TRUE,
      NULL);

  g_mutex_lock(&widget_scan_mutex);

  while ( TRUE )
  {
    for(iter=widgets_remove; iter; iter=g_list_next(iter))
      widgets_scan = g_list_remove(widgets_scan, iter->data);
    for(iter=widgets_add; iter; iter=g_list_next(iter))
      if(!g_list_find(widgets_scan, iter->data))
        widgets_scan = g_list_append(widgets_scan, iter->data);
    g_clear_pointer(&widgets_remove, g_list_free);
    g_clear_pointer(&widgets_add, g_list_free);
    g_mutex_unlock(&widget_scan_mutex);

    scanner_invalidate();
    module_invalidate_all();
    timer = G_MAXINT64;
    ctime = g_get_monotonic_time();

    for(iter=widgets_scan; iter; iter=g_list_next(iter))
    {
      g_mutex_lock(&base_widget_live_mutex);
      if(g_ptr_array_find(base_widgets, iter->data, NULL))
      {
        priv = base_widget_get_instance_private(BASE_WIDGET(iter->data));
        if(priv->next_poll <= ctime)
        {
          if(BASE_WIDGET_GET_CLASS(iter->data)->always_update ||
              gtk_widget_is_visible(iter->data))
            base_widget_update(iter->data);
          priv->next_poll = priv->interval>0? ctime + priv->interval :
            G_MAXINT64;
        }
        timer = MIN(timer, priv->next_poll);
      }
      g_mutex_unlock(&base_widget_live_mutex);
    }
    if(timer != G_MAXINT64)
      next_poll = timer;
    g_mutex_lock(&widget_scan_mutex);
    g_cond_wait_until(&scanner_thread_cond, &widget_scan_mutex, timer);
  }
}

void base_widget_autoexec ( GtkWidget *self, gpointer data )
{
  BaseWidgetPrivate *priv;
  GBytes *action;

  if(GTK_IS_CONTAINER(self))
    gtk_container_forall(GTK_CONTAINER(self), base_widget_autoexec, data);

  if(!IS_BASE_WIDGET(self))
    return;

  priv = base_widget_get_instance_private(BASE_WIDGET(self));
  if( (action = base_widget_get_action(self, 0, 0)) )
    vm_run_action(action, self, NULL, wintree_from_id(wintree_get_focus()),
        NULL, priv->store, NULL);
}

gboolean base_widget_configure ( GtkWidget *self )
{
  BaseWidgetPrivate *priv;
  GBytes *action;

  g_return_val_if_fail(IS_BASE_WIDGET(self), G_SOURCE_REMOVE);

  priv = base_widget_get_instance_private(BASE_WIDGET(self));
  if( (action = base_widget_get_action(self, BASE_WIDGET_ACTION_CONFIGURE, 0)) )
    vm_run_action(action, self, NULL, wintree_from_id(wintree_get_focus()),
        NULL, priv->store, NULL);

  return G_SOURCE_REMOVE;
}
