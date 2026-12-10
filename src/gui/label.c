/* This entire file is licensed under GNU General Public License v3.0
 *
 * Copyright 2022- sfwbar maintainers
 */

#include "gui/label.h"

G_DEFINE_TYPE_WITH_CODE (Label, label, BASE_WIDGET_TYPE, G_ADD_PRIVATE (Label))

enum {
  LABEL_ELLIPSIZE = 1,
  LABEL_WRAP,
  LABEL_ALIGN
};

static void label_update_value ( GtkWidget *self )
{
  LabelPrivate *priv;
  value_t value;

  g_return_if_fail(IS_LABEL(self));
  priv = label_get_instance_private(LABEL(self));

  if(!value_is_string(value = base_widget_get_value(self)))
    return;
  if(value_get_string(value) && *(value_get_string(value)) &&
      pango_parse_markup(value_get_string(value), -1, 0, NULL, NULL, NULL,
        NULL))
    gtk_label_set_markup(GTK_LABEL(priv->label), value_get_string(value));
  else
    gtk_label_set_text(GTK_LABEL(priv->label), value_get_string(value));
}

static void label_get_property ( GObject *self, guint id, GValue *value,
    GParamSpec *spec )
{
  LabelPrivate *priv;

  priv = label_get_instance_private(LABEL(self));

  switch(id)
  {
    case LABEL_ELLIPSIZE:
      g_value_set_enum(value, priv->ellipsize);
      break;
    case LABEL_WRAP:
      g_value_set_enum(value, priv->wrap);
      break;
    case LABEL_ALIGN:
      g_value_set_double(value, priv->align);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID(self, id, spec);
  }
}

static void label_set_property ( GObject *self, guint id, const GValue *value,
    GParamSpec *spec )
{
  LabelPrivate *priv;

  priv = label_get_instance_private(LABEL(self));
  switch(id)
  {
    case LABEL_ELLIPSIZE:
      priv->ellipsize = g_value_get_enum(value);
      if(priv->ellipsize != TRISTATE_UNINIT)
        gtk_label_set_ellipsize(GTK_LABEL(priv->label), priv->ellipsize);
      break;
    case LABEL_WRAP:
      priv->wrap = g_value_get_enum(value);
      if(priv->wrap != TRISTATE_UNINIT)
        gtk_label_set_line_wrap(GTK_LABEL(priv->label), priv->wrap);
      break;
    case LABEL_ALIGN:
      priv->align = g_value_get_double(value);
      if(priv->align >= 0)
        gtk_label_set_xalign(GTK_LABEL(priv->label), priv->align);
      break;
    default:
      G_OBJECT_WARN_INVALID_PROPERTY_ID(self, id, spec);
  }
}

static void label_mirror ( GtkWidget *dest, GtkWidget *src )
{
  BASE_WIDGET_CLASS(label_parent_class)->mirror(dest, src);

  g_object_bind_property(G_OBJECT(src), "align",
      G_OBJECT(dest), "align", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "wrap",
      G_OBJECT(dest), "wrap", G_BINDING_SYNC_CREATE);
  g_object_bind_property(G_OBJECT(src), "ellipsize",
      G_OBJECT(dest), "ellipsize", G_BINDING_SYNC_CREATE);
}

static void label_class_init ( LabelClass *kclass )
{
  GtkWidgetClass *widget_class = g_type_class_ref(GTK_TYPE_WIDGET);

  BASE_WIDGET_CLASS(kclass)->update_value = label_update_value;
  BASE_WIDGET_CLASS(kclass)->mirror = label_mirror;
  G_OBJECT_CLASS(kclass)->get_property = label_get_property;
  G_OBJECT_CLASS(kclass)->set_property = label_set_property;

  g_object_class_install_property(G_OBJECT_CLASS(kclass), LABEL_ELLIPSIZE,
      g_param_spec_enum("ellipsize", "ellipsize text", "sfwbar_config",
        g_type_from_name("tristate"), TRISTATE_UNINIT,
        G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), LABEL_WRAP,
      g_param_spec_enum("wrap", "wrap text", "sfwbar_config",
        g_type_from_name("tristate"), TRISTATE_UNINIT,
        G_PARAM_READWRITE | G_PARAM_CONSTRUCT));
  g_object_class_install_property(G_OBJECT_CLASS(kclass), LABEL_ALIGN,
      g_param_spec_double("align", "text alignment", "sfwbar_config", -1, 1, -1,
        G_PARAM_READWRITE | G_PARAM_CONSTRUCT));

  gtk_widget_class_install_style_property(widget_class,
    g_param_spec_double("align","text alignment","text alignment",
      0.0, 1.0, 0.5, G_PARAM_READABLE));
  gtk_widget_class_install_style_property(widget_class,
    g_param_spec_boolean("ellipsize","ellipsize text","ellipsize text",
      TRUE, G_PARAM_READABLE));
  gtk_widget_class_install_style_property(widget_class,
    g_param_spec_boolean("wrap","wap label text","wrap label text",
       FALSE, G_PARAM_READABLE));
}

static void label_init ( Label *self )
{
  LabelPrivate *priv;

  priv = label_get_instance_private(LABEL(self));

  priv->label = gtk_label_new("");
  gtk_label_set_ellipsize(GTK_LABEL(priv->label), PANGO_ELLIPSIZE_END);
  gtk_label_set_line_wrap(GTK_LABEL(priv->label), TRUE);
  gtk_label_set_line_wrap_mode(GTK_LABEL(priv->label), PANGO_WRAP_WORD_CHAR);
  gtk_container_add(GTK_CONTAINER(self), priv->label);
}
