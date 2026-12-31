// BigTime Rain — a large-print watchface.
//   top left : weekday and date
//   top right: hourly precipitation for the next 12 hours, today's low / high,
//              name of the place the forecast is for
//   bottom   : hh mm ss in large seven-segment digits
#include <pebble.h>

#define HOURS 12
#define PERSIST_KEY_FORECAST 1
#define REFRESH_MINUTES 30
#define BAR_CAP_TENTHS 50  // 5.0 mm/h fills the graph
#define PLACE_LEN 20

typedef struct {
  int32_t start;          // epoch of the first hourly value, 0 = no data
  uint8_t precip[HOURS];  // 0.1 mm/h
  int16_t temp_min;
  int16_t temp_max;
  char place[PLACE_LEN];  // upper-case ASCII, empty if unknown
} Forecast;

static Window *s_window;
static Layer *s_top_layer;
static Layer *s_time_layer;
static Forecast s_forecast;
static struct tm s_now;
static GFont s_font_wday, s_font_date, s_font_temp, s_font_small;

// ---- seven-segment digits -------------------------------------------------

// bit order: a b c d e f g (top, top-right, bottom-right, bottom, bottom-left,
// top-left, middle)
static const uint8_t SEGMENTS[10] = {
  0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F,
};

#define ACCENT GColorChromeYellow

// Strokes overlap at the corners so each digit reads as one continuous shape;
// the rounded bar ends soften the outer corners.
static void prv_draw_digit(GContext *ctx, int digit, GRect r, int t) {
  const uint8_t s = SEGMENTS[digit];
  const int x = r.origin.x, y = r.origin.y, w = r.size.w, h = r.size.h;
  const int half = (h - t) / 2;
  const int rad = t / 2;
  if (s & 0x01) graphics_fill_rect(ctx, GRect(x, y, w, t), rad, GCornersAll);
  if (s & 0x02) graphics_fill_rect(ctx, GRect(x + w - t, y, t, half + t), rad, GCornersAll);
  if (s & 0x04) graphics_fill_rect(ctx, GRect(x + w - t, y + half, t, h - half), rad, GCornersAll);
  if (s & 0x08) graphics_fill_rect(ctx, GRect(x, y + h - t, w, t), rad, GCornersAll);
  if (s & 0x10) graphics_fill_rect(ctx, GRect(x, y + half, t, h - half), rad, GCornersAll);
  if (s & 0x20) graphics_fill_rect(ctx, GRect(x, y, t, half + t), rad, GCornersAll);
  if (s & 0x40) graphics_fill_rect(ctx, GRect(x, y + half, w, t), rad, GCornersAll);
}

static void prv_time_update(Layer *layer, GContext *ctx) {
  const GRect b = layer_get_bounds(layer);
  // six digits, a small gap inside each pair, a wide gap between pairs
  const int pair_gap = b.size.w / 16;
  const int digit_gap = b.size.w / 40;
  const int margin = 2;
  const int dw = (b.size.w - 2 * margin - 2 * pair_gap - 3 * digit_gap) / 6;
  const int thick = dw * 27 / 100;
  const int used = 6 * dw + 3 * digit_gap + 2 * pair_gap;
  int x = (b.size.w - used) / 2;

  // always 24-hour, matching the graph's hour axis
  const int values[3] = { s_now.tm_hour, s_now.tm_min, s_now.tm_sec };
  const GColor colors[3] = { GColorWhite, GColorWhite, ACCENT };

  for (int i = 0; i < 3; i++) {
    graphics_context_set_fill_color(ctx, colors[i]);
    prv_draw_digit(ctx, values[i] / 10, GRect(x, 0, dw, b.size.h), thick);
    x += dw + digit_gap;
    prv_draw_digit(ctx, values[i] % 10, GRect(x, 0, dw, b.size.h), thick);
    x += dw;
    if (i < 2) {
      // separator dots between the pairs
      const int dot = pair_gap / 2;
      const int dx = x + (pair_gap - dot) / 2;
      graphics_context_set_fill_color(ctx, GColorDarkGray);
      graphics_fill_circle(ctx, GPoint(dx + dot / 2, b.size.h * 33 / 100), dot / 2);
      graphics_fill_circle(ctx, GPoint(dx + dot / 2, b.size.h * 67 / 100), dot / 2);
    }
    x += pair_gap;
  }
}

// ---- top area ---------------------------------------------------------------

static bool prv_forecast_valid(void) {
  if (s_forecast.start == 0) return false;
  const time_t age = time(NULL) - s_forecast.start;
  return age >= 0 && age < HOURS * SECONDS_PER_HOUR;
}

// Bar graph: vertical axis is rainfall in mm/h (0 to 5), horizontal axis is
// the hour of day. r is the whole graph area including both axes' labels.
static void prv_draw_graph(GContext *ctx, GRect r) {
  const GFont label = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  const GFont unit = fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD);
  const int axis_w = 20;
  const int label_h = 18;
  const int bar_pitch = (r.size.w - axis_w) / HOURS;
  const int bar_w = bar_pitch - 1;
  const int x0 = r.origin.x + r.size.w - bar_pitch * HOURS;
  const int base_y = r.origin.y + r.size.h - label_h;
  const int max_h = base_y - r.origin.y - 6;  // height of 5 mm/h
  const int top_y = base_y - max_h;

  // axes
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  graphics_fill_rect(ctx, GRect(x0 - 2, top_y - 4, 1, max_h + 5), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(x0 - 2, base_y, bar_pitch * HOURS + 2, 1), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(x0 - 5, top_y, 3, 1), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(x0 - 4, top_y + max_h / 2, 2, 1), 0, GCornerNone);
  for (int i = 0; i <= HOURS; i += 3) {
    graphics_fill_rect(ctx, GRect(x0 + i * bar_pitch - 1, base_y, 1, 3), 0, GCornerNone);
  }

  // vertical axis: scale maximum and unit
  graphics_context_set_text_color(ctx, GColorLightGray);
  graphics_draw_text(ctx, "5", label, GRect(r.origin.x, top_y - 13, axis_w - 6, 20),
                     GTextOverflowModeFill, GTextAlignmentRight, NULL);
  graphics_draw_text(ctx, "mm", unit, GRect(r.origin.x - 2, top_y + 6, axis_w, 16),
                     GTextOverflowModeFill, GTextAlignmentCenter, NULL);

  const int shift = (int)((time(NULL) - s_forecast.start) / SECONDS_PER_HOUR);

  // horizontal axis: hour of day at the start, middle and end
  const time_t first = (time_t)s_forecast.start + shift * SECONDS_PER_HOUR;
  const int hour0 = localtime(&first)->tm_hour;
  const GTextAlignment align[3] = { GTextAlignmentLeft, GTextAlignmentCenter, GTextAlignmentRight };
  for (int k = 0; k < 3; k++) {
    char buf[4];
    snprintf(buf, sizeof(buf), "%d", (hour0 + k * 6) % 24);
    const int cx = x0 + k * 6 * bar_pitch;
    const int lx = k == 0 ? cx - 3 : k == 1 ? cx - 14 : cx - 28;
    graphics_draw_text(ctx, buf, label, GRect(lx, base_y, 28, label_h + 2),
                       GTextOverflowModeFill, align[k], NULL);
  }

  for (int i = 0; i < HOURS; i++) {
    const int src = i + shift;
    if (src < 0 || src >= HOURS) continue;
    const int v = s_forecast.precip[src];
    if (v == 0) continue;
    int h = v * max_h / BAR_CAP_TENTHS;
    if (h < 3) h = 3;
    if (h > max_h + 4) h = max_h + 4;
    GColor c = GColorCyan;
    if (v >= BAR_CAP_TENTHS) {
      c = GColorOrange;
    } else if (v >= 10) {
      c = GColorVividCerulean;
    }
    graphics_context_set_fill_color(ctx, c);
    graphics_fill_rect(ctx, GRect(x0 + i * bar_pitch, base_y - h, bar_w, h), 2, GCornersTop);
  }
}

static void prv_top_update(Layer *layer, GContext *ctx) {
  const GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  graphics_fill_rect(ctx, GRect(4, b.size.h - 4, b.size.w - 8, 1), 0, GCornerNone);
  const int left_w = b.size.w * 53 / 100;

  // left: weekday, month/day
  static const char *const WDAY[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
  char date[24];
  snprintf(date, sizeof(date), "%d/%d", s_now.tm_mon + 1, s_now.tm_mday);
  graphics_context_set_text_color(ctx, s_now.tm_wday == 0 ? GColorSunsetOrange :
                                       s_now.tm_wday == 6 ? GColorPictonBlue : ACCENT);
  graphics_draw_text(ctx, WDAY[s_now.tm_wday], s_font_wday, GRect(2, 0, left_w, 62),
                     GTextOverflowModeFill, GTextAlignmentLeft, NULL);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, date, s_font_date, GRect(1, 62, left_w, 58),
                     GTextOverflowModeFill, GTextAlignmentLeft, NULL);

  // right: precipitation graph, low / high
  const int rx = left_w + 2;
  const int rw = b.size.w - rx;
  const GRect graph = GRect(rx, 2, rw, 64);
  const GRect temps = GRect(rx, 66, rw, 44);
  const GRect place = GRect(rx, 106, rw, 24);
  if (!prv_forecast_valid()) {
    graphics_context_set_text_color(ctx, GColorLightGray);
    graphics_draw_text(ctx, "--/--", s_font_temp, temps, GTextOverflowModeFill,
                       GTextAlignmentCenter, NULL);
    return;
  }
  prv_draw_graph(ctx, graph);

  // low / high, laid out as one centred run so the two colours stay together
  char lo[12], hi[12];
  snprintf(lo, sizeof(lo), "%d", s_forecast.temp_min);
  snprintf(hi, sizeof(hi), "%d", s_forecast.temp_max);
  const char *parts[4] = { lo, "/", hi, "\u00b0C" };
  const GColor colors[4] = { GColorPictonBlue, GColorDarkGray, GColorSunsetOrange,
                             GColorLightGray };
  const GFont fonts[4] = { s_font_temp, s_font_temp, s_font_temp, s_font_small };
  int widths[4], total = 0;
  for (int i = 0; i < 4; i++) {
    widths[i] = graphics_text_layout_get_content_size(parts[i], fonts[i], GRect(0, 0, 200, 44),
                    GTextOverflowModeFill, GTextAlignmentLeft).w;
    total += widths[i];
  }
  int x = temps.origin.x + (temps.size.w - total) / 2;
  if (x < temps.origin.x) x = temps.origin.x;
  for (int i = 0; i < 4; i++) {
    graphics_context_set_text_color(ctx, colors[i]);
    // the unit is set small, with a 2 px gap after the high temperature
    graphics_draw_text(ctx, parts[i], fonts[i],
                       GRect(x + (i == 3 ? 2 : 0), temps.origin.y, widths[i] + 4, 44),
                       GTextOverflowModeFill, GTextAlignmentLeft, NULL);
    x += widths[i];
  }

  if (s_forecast.place[0]) {
    graphics_context_set_text_color(ctx, GColorLightGray);
    graphics_draw_text(ctx, s_forecast.place, s_font_small, place,
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  }
}

// ---- phone link ---------------------------------------------------------------

static void prv_request_forecast(void) {
  DictionaryIterator *iter;
  if (app_message_outbox_begin(&iter) != APP_MSG_OK) return;
  dict_write_uint8(iter, MESSAGE_KEY_REQUEST, 1);
  app_message_outbox_send();
}

static void prv_inbox_received(DictionaryIterator *iter, void *context) {
  const Tuple *start = dict_find(iter, MESSAGE_KEY_START);
  const Tuple *precip = dict_find(iter, MESSAGE_KEY_PRECIP);
  const Tuple *tmin = dict_find(iter, MESSAGE_KEY_TEMP_MIN);
  const Tuple *tmax = dict_find(iter, MESSAGE_KEY_TEMP_MAX);
  if (!start || !precip || !tmin || !tmax || precip->length < HOURS) return;

  s_forecast.start = start->value->int32;
  memcpy(s_forecast.precip, precip->value->data, HOURS);
  s_forecast.temp_min = (int16_t)tmin->value->int32;
  s_forecast.temp_max = (int16_t)tmax->value->int32;
  const Tuple *place = dict_find(iter, MESSAGE_KEY_PLACE);
  memset(s_forecast.place, 0, PLACE_LEN);
  if (place && place->type == TUPLE_CSTRING) {
    strncpy(s_forecast.place, place->value->cstring, PLACE_LEN - 1);
  }
  persist_write_data(PERSIST_KEY_FORECAST, &s_forecast, sizeof(s_forecast));
  layer_mark_dirty(s_top_layer);
}

// ---- lifecycle ------------------------------------------------------------------

static void prv_tick(struct tm *tick_time, TimeUnits changed) {
  s_now = *tick_time;
  layer_mark_dirty(s_time_layer);
  if (changed & MINUTE_UNIT) {
    layer_mark_dirty(s_top_layer);
    if (tick_time->tm_min % REFRESH_MINUTES == 0) {
      prv_request_forecast();
    }
  }
}

static void prv_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  const GRect b = layer_get_bounds(root);
  const int time_h = b.size.w * 42 / 100;
  const int top_h = b.size.h - time_h - 8;

  s_top_layer = layer_create(GRect(0, 0, b.size.w, top_h));
  layer_set_update_proc(s_top_layer, prv_top_update);
  layer_add_child(root, s_top_layer);

  s_time_layer = layer_create(GRect(0, top_h + 2, b.size.w, time_h));
  layer_set_update_proc(s_time_layer, prv_time_update);
  layer_add_child(root, s_time_layer);
}

static void prv_window_unload(Window *window) {
  layer_destroy(s_top_layer);
  layer_destroy(s_time_layer);
}

static void prv_init(void) {
  if (persist_read_data(PERSIST_KEY_FORECAST, &s_forecast, sizeof(s_forecast)) !=
      (int)sizeof(s_forecast)) {
    memset(&s_forecast, 0, sizeof(s_forecast));
  }
  const time_t t = time(NULL);
  s_now = *localtime(&t);

  s_font_wday = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_BEBAS_WDAY_56));
  s_font_date = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_BEBAS_DATE_52));
  s_font_temp = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_BEBAS_TEMP_38));
  s_font_small = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_BEBAS_SMALL_20));

  s_window = window_create();
  window_set_background_color(s_window, GColorBlack);
  window_set_window_handlers(s_window, (WindowHandlers) {
    .load = prv_window_load,
    .unload = prv_window_unload,
  });
  window_stack_push(s_window, false);

  app_message_register_inbox_received(prv_inbox_received);
  app_message_open(192, 32);
  tick_timer_service_subscribe(SECOND_UNIT, prv_tick);
}

static void prv_deinit(void) {
  tick_timer_service_unsubscribe();
  window_destroy(s_window);
  fonts_unload_custom_font(s_font_wday);
  fonts_unload_custom_font(s_font_date);
  fonts_unload_custom_font(s_font_temp);
  fonts_unload_custom_font(s_font_small);
}

int main(void) {
  prv_init();
  app_event_loop();
  prv_deinit();
}
