/* This entire file is licensed under GNU General Public License v3.0
 *
 * Copyright 2022- sfwbar maintainers
 */

#include "gui/bar.h"
#include "gui/css.h"
#include "gui/flowgrid.h"
#include "gui/menu.h"
#include "gui/monitor.h"
#include "gui/scaleimage.h"
#include "gui/tray.h"
#include "gui/trayitem.h"
#include "util/string.h"

G_DEFINE_TYPE_WITH_CODE (TrayItem, tray_item, FLOW_ITEM_TYPE,
    G_ADD_PRIVATE (TrayItem))

void tray_item_update ( GtkWidget *self )
{
  TrayItemPrivate *priv;
  gchar *tooltip, *class;

  g_return_if_fail(IS_TRAY_ITEM(self));
  priv = tray_item_get_instance_private(TRAY_ITEM(self));

  if(priv->sni->string[SNI_PROP_ID] && *priv->sni->string[SNI_PROP_ID] &&
      g_strcmp0(priv->id, priv->sni->string[SNI_PROP_ID]))
  {
    str_assign(&priv->id, g_strdup(priv->sni->string[SNI_PROP_ID]));
    class = g_strcanon(g_strdup(priv->sni->string[SNI_PROP_ID]),
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-", '-');
    css_set_class(priv->button, class, TRUE);
    g_free(class);
  }
  if(!priv->invalid)
    return;
  priv->invalid = FALSE;

  if( (tooltip = sni_item_tooltip(priv->sni)) ||
      (tooltip = priv->sni->string[SNI_PROP_TITLE]) )
  {
    gtk_widget_set_tooltip_markup(priv->button, tooltip);
    gtk_widget_set_has_tooltip(priv->button, TRUE);
  }
  else
    gtk_widget_set_has_tooltip(priv->button, FALSE);

  if(priv->sni->string[SNI_PROP_STATUS])
  {
    css_set_class(priv->button, "attention",
        priv->sni->string[SNI_PROP_STATUS][0]=='N');
    css_set_class(priv->button, "passive",
        priv->sni->string[SNI_PROP_STATUS][0]=='P');
  }

  scale_image_set_image(priv->icon, sni_item_icon(priv->sni),
      priv->sni->string[SNI_PROP_THEME]);

  if(priv->sni->string[SNI_PROP_LABEL] && *(priv->sni->string[SNI_PROP_LABEL]))
  {
    gtk_label_set_markup(GTK_LABEL(priv->label),
        priv->sni->string[SNI_PROP_LABEL]);
    gtk_label_set_markup(GTK_LABEL(priv->guide),
        priv->sni->string[SNI_PROP_LGUIDE]?
        priv->sni->string[SNI_PROP_LGUIDE] : "");
    css_set_class(priv->label, "hidden", FALSE);
    css_set_class(priv->guide, "hidden", FALSE);
  }
  else
  {
    css_set_class(priv->label, "hidden", TRUE);
    css_set_class(priv->guide, "hidden", TRUE);
  }
}

sni_item_t *tray_item_get_sni ( GtkWidget *self )
{
  TrayItemPrivate *priv;

  g_return_val_if_fail(IS_TRAY_ITEM(self),NULL);
  priv = tray_item_get_instance_private(TRAY_ITEM(self));

  return priv->sni;
}

static gboolean tray_item_action_exec ( GtkWidget *self, gint slot,
    GdkEvent *ev )
{
  TrayItemPrivate *priv;
  GtkAllocation alloc, walloc;
  GdkRectangle geo;
  gchar *method = NULL, *dir;
  gint32 x, y, delta;

  g_return_val_if_fail(IS_TRAY_ITEM(self), FALSE);
  priv = tray_item_get_instance_private(TRAY_ITEM(self));

  if(!ev || !priv->sni)
    return FALSE;

  if(ev->type == GDK_SCROLL)
  {
    if( ev->scroll.direction == GDK_SCROLL_DOWN ||
        ev->scroll.direction == GDK_SCROLL_RIGHT )
      delta=1;
    else
      delta=-1;
    if( ev->scroll.direction == GDK_SCROLL_DOWN ||
        ev->scroll.direction == GDK_SCROLL_UP )
      dir = "vertical";
    else
      dir = "horizontal";

    g_debug("sni %s: dimension: %s, delta: %d", priv->sni->dest, dir, delta);
    g_dbus_connection_call(sni_get_connection(), priv->sni->dest,
        priv->sni->path, priv->sni->iface, "Scroll",
        g_variant_new("(is)", delta, dir), NULL, G_DBUS_CALL_FLAGS_NONE, -1,
        NULL, NULL, NULL);
    return TRUE;
  }

  if(ev->type == GDK_BUTTON_RELEASE)
  {
    g_debug("sni %s: button: %d", priv->sni->dest, ev->button.button);
    if((ev->button.button == 1 && priv->sni->menu) || ev->button.button == 3)
    {
      if(priv->sni->menu_path)
        menu_popup(self, priv->sni->menu_obj, ev, NULL, NULL);
      else
        method = "ContextMenu";
    }
    else if(ev->button.button == 1)
      method = "Activate";
    else if(ev->button.button == 2)
      method = "SecondaryActivate";
    else
      return FALSE;

    gdk_monitor_get_geometry(monitor_from_widget(self), &geo);
    gtk_widget_get_allocation(self, &alloc);
    gtk_widget_get_allocation(gtk_widget_get_toplevel(self), &walloc);

    switch(bar_get_toplevel_dir(self))
    {
      case GTK_POS_RIGHT:
        x = geo.width - walloc.width + ev->button.x + alloc.x;
        y = ev->button.y + alloc.y;
        break;
      case GTK_POS_LEFT:
        x = walloc.width;
        y = ev->button.y + alloc.y;
        break;
      case GTK_POS_TOP:
        y = walloc.height;
        x = ev->button.x + alloc.x;
        break;
      default:
        y = geo.height - walloc.height;
        x = ev->button.x + alloc.x;
    }

    // call event at 0,0 to avoid menu popping up under the bar
    if(method)
    {
      g_debug("sni: calling %s on %s at ( %d, %d )", method, priv->sni->dest,
          x,y);
      g_dbus_connection_call(sni_get_connection(), priv->sni->dest,
          priv->sni->path, priv->sni->iface, method,
          g_variant_new("(ii)", 0, 0), NULL, G_DBUS_CALL_FLAGS_NONE, -1,
          NULL, NULL, NULL);
    }
    return TRUE;
  }
  return FALSE;
}

static gint tray_item_compare ( GtkWidget *a, GtkWidget *b, GtkWidget *parent )
{
  TrayItemPrivate *p1, *p2;
  GPtrArray *order;
  guint i1, i2;
  gint cmp;

  g_return_val_if_fail(IS_TRAY_ITEM(a), 0);
  g_return_val_if_fail(IS_TRAY_ITEM(b), 0);

  p1 = tray_item_get_instance_private(TRAY_ITEM(a));
  p2 = tray_item_get_instance_private(TRAY_ITEM(b));

  g_object_get(flow_item_get_parent(a), "order", &order, NULL);
  if(!order || !g_ptr_array_find_with_equal_func(order,
        p1->sni->string[SNI_PROP_ID], g_str_equal, &i1))
    i1 = G_MAXUINT;
  if(!order || !g_ptr_array_find_with_equal_func(order,
        p2->sni->string[SNI_PROP_ID], g_str_equal, &i2))
    i2 = G_MAXUINT;
  g_clear_pointer(&order, g_ptr_array_unref);

  if(i1 != i2)
    return i1 < i2 ? -1 : 1;

  cmp = g_strcmp0(p1->sni->string[SNI_PROP_ID],
      p2->sni->string[SNI_PROP_ID]);
  return cmp;
}

static void tray_item_invalidate ( GtkWidget *self )
{
  TrayItemPrivate *priv;

  if(!self)
    return;

  g_return_if_fail(IS_TRAY_ITEM(self));
  priv = tray_item_get_instance_private(TRAY_ITEM(self));

  flow_grid_invalidate(priv->tray);
  priv->invalid = TRUE;
}

static void tray_item_finalize ( GObject *self )
{
  TrayItemPrivate *priv;

  g_return_if_fail(IS_TRAY_ITEM(self));
  priv = tray_item_get_instance_private(TRAY_ITEM(self));

  g_clear_pointer(&priv->id, g_free);
}

static void tray_item_class_init ( TrayItemClass *kclass )
{
  BASE_WIDGET_CLASS(kclass)->action_exec = tray_item_action_exec;
  FLOW_ITEM_CLASS(kclass)->update = tray_item_update;
  FLOW_ITEM_CLASS(kclass)->compare = tray_item_compare;
  FLOW_ITEM_CLASS(kclass)->invalidate = tray_item_invalidate;
  FLOW_ITEM_CLASS(kclass)->get_source =
    (void *(*)(GtkWidget *))tray_item_get_sni;
  G_OBJECT_CLASS(kclass)->finalize = tray_item_finalize;
}

static void tray_item_init ( TrayItem *self )
{
}

GtkWidget *tray_item_new( sni_item_t *sni, GtkWidget *tray )
{
  GtkWidget *self;
  GtkWidget *box;
  TrayItemPrivate *priv;
  gint dir;

  g_return_val_if_fail(sni && tray, NULL);
  self = GTK_WIDGET(g_object_new(tray_item_get_type(), NULL));
  priv = tray_item_get_instance_private(TRAY_ITEM(self));

  priv->button = gtk_button_new();
  gtk_container_add(GTK_CONTAINER(self), priv->button);
  gtk_widget_set_name(priv->button, "tray_item");
  dir = base_widget_get_direction(self);
  box = gtk_grid_new();
  gtk_container_add(GTK_CONTAINER(priv->button), box);
  flow_item_dnd_enable(tray, self, priv->button);

  priv->icon = scale_image_new();
  priv->label = gtk_label_new("");
  // the guide shares the cell of the label and is never drawn, so the cell
  // keeps the width of the XAyatanaLabelGuide text in the label's own style
  priv->guide = gtk_label_new("");
  gtk_widget_set_opacity(priv->guide, 0.0);
  priv->sni = sni;
  priv->tray = tray;
  priv->invalid = TRUE;

  gtk_grid_attach_next_to(GTK_GRID(box), priv->icon, NULL, dir, 1, 1);
  gtk_grid_attach_next_to(GTK_GRID(box), priv->label, priv->icon, dir, 1, 1);
  gtk_grid_attach_next_to(GTK_GRID(box), priv->guide, priv->icon, dir, 1, 1);

  g_object_ref_sink(self);
  flow_grid_add_child(tray, self);

  gtk_widget_add_events(GTK_WIDGET(self), GDK_SCROLL_MASK);
  return self;
}
