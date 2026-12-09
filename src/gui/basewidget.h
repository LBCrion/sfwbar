#ifndef __BASE_WIDGET_H__
#define __BASE_WIDGET_H__

#include "vm/expr.h"
#include "vm/vm.h"

#define BASE_WIDGET_TYPE            (base_widget_get_type())
#define BASE_WIDGET_CLASS(klass)    (G_TYPE_CHECK_CLASS_CAST((klass), BASE_WIDGET_TYPE, BaseWidgetClass))
#define BASE_WIDGET(obj)            (G_TYPE_CHECK_INSTANCE_CAST((obj), BASE_WIDGET_TYPE, BaseWidget))
#define IS_BASE_WIDGET(obj)         (G_TYPE_CHECK_INSTANCE_TYPE((obj), BASE_WIDGET_TYPE))
#define IS_BASE_WIDGET_CLASS(klass) (G_TYPE_CHECK_CLASS_TYPE((klass), BASE_WIDGET_TYPE))
#define BASE_WIDGET_GET_CLASS(obj)  (G_TYPE_INSTANCE_GET_CLASS((obj), BASE_WIDGET_TYPE, BaseWidgetClass))

typedef struct _BaseWidgetClass BaseWidgetClass;
typedef struct _BaseWidget BaseWidget;

typedef enum {
  TRISTATE_UNINIT = 2,
  TRISTATE_TRUE = TRUE,
  TRISTATE_FALSE = FALSE
} tristate_t;

struct _BaseWidget
{
  GtkEventBox widget;
};

struct _BaseWidgetClass
{
  GtkEventBoxClass parent_class;

  void (*update_value)(GtkWidget *self);
  void (*set_direction)(GtkWidget *self, gint dir);
  void (*mirror)(GtkWidget *self, GtkWidget *src);
  gboolean (*action_exec)( GtkWidget *self, gint slot, GdkEvent *ev );
  void (*action_configure)( GtkWidget *self, gint slot );
  gboolean (*dnd_motion)(GtkWidget *, GdkDragContext *, gint, gint, guint);
  void (*dnd_leave)(GtkWidget *, GdkDragContext *, guint);

  gboolean always_update;
  gboolean custom_tooltip;
};

typedef struct _BaseWidgetPrivate BaseWidgetPrivate;

struct _BaseWidgetPrivate
{
  gchar *id;
  gchar *css;
  gchar *class;
  expr_cache_t *style;
  expr_cache_t *value;
  expr_cache_t *tooltip;
  gint64 interval;
  gint64 next_poll;
  gint maxw, maxh;
  GPtrArray *triggers;
  gint dir;
  gboolean local_state;
  gboolean is_drag_dest;
  gboolean drag_enter;
  gboolean disabled;
  guint user_state;
  GdkRectangle rect;
  GtkCssProvider *provider;
  GPtrArray *actions;
  GList *mirror_children;
  GtkWidget *mirror_parent;
  vm_store_t *store, *pstore;
  tristate_t hexpand, vexpand;
  gint halign, valign, direction;
  GdkGravity wanchor, manchor;
};

typedef struct _base_widget_attachment {
  GBytes *action;
  gint event;
  GdkModifierType mods;
} base_widget_attachment_t;

GType base_widget_get_type ( void );

enum {
  BASE_WIDGET_ACTION_INIT = 0,
  BASE_WIDGET_ACTION_LEFTCLICK = 1,
  BASE_WIDGET_ACTION_MIDDLECLICK = 2,
  BASE_WIDGET_ACTION_RIGHTCLICK = 3,
  BASE_WIDGET_ACTION_SCROLLUP = 4,
  BASE_WIDGET_ACTION_SCROLLDOWN = 5,
  BASE_WIDGET_ACTION_SCROLLLEFT = 6,
  BASE_WIDGET_ACTION_SCROLLRIGHT = 7,
  BASE_WIDGET_ACTION_DRAG = 8,
  BASE_WIDGET_ACTION_CONFIGURE = 9,
  BASE_WIDGET_ACTION_DOUBLECLICK = 10,
  BASE_WIDGET_ACTION_LAST
};

void base_widget_set_state ( GtkWidget *self, guint16 mask, gboolean state );
void base_widget_set_action ( GtkWidget *, gint, GdkModifierType, GBytes *);
void base_widget_set_max_width ( GtkWidget *self, guint x );
void base_widget_set_max_height ( GtkWidget *self, guint x );
vm_store_t * base_widget_get_store ( GtkWidget *self );
GList *base_widget_get_mirror_children ( GtkWidget *self );
GtkWidget *base_widget_get_mirror_parent ( GtkWidget *self );
gchar *base_widget_get_id ( GtkWidget *self );
GtkWidget *base_widget_get_child ( GtkWidget *self );
GtkWidget *base_widget_from_child ( GtkWidget *widget );
GtkWidget *base_widget_get_parent ( GtkWidget *widget );
value_t base_widget_get_value ( GtkWidget *self );
GBytes *base_widget_get_action ( GtkWidget *self, gint, GdkModifierType );
gpointer base_widget_scanner_thread ( GMainContext *gmc );
guint16 base_widget_state_build ( GtkWidget *self, window_t *win );
void base_widget_autoexec ( GtkWidget *self, gpointer data );
GtkWidget *base_widget_mirror ( GtkWidget *src );
GdkModifierType base_widget_get_modifiers ( GtkWidget *self );
void base_widget_set_direction ( GtkWidget *self, gint dir );
gint base_widget_get_direction ( GtkWidget *self );
gboolean base_widget_action_exec ( GtkWidget *, gint, GdkEvent *);
gboolean base_widget_check_action_slot ( GtkWidget *self, gint slot );
void base_widget_action_configure ( GtkWidget *self, gint slot );
gboolean base_widget_trigger_cb ( GtkWidget *self );
GPtrArray *base_widget_attachment_new_array ( GBytes *code, gint ev,
    GdkModifierType mods );
gboolean base_widget_configure ( GtkWidget *self );
void base_widget_set_parent ( GtkWidget *self, GtkWidget *parent );

#endif
