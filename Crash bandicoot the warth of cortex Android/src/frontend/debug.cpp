#include "frontend/debug.h"

#include <float.h>
#include <stdarg.h>

#include "app.h"
#include "frontend/ui.h"
#include "imgui.h"

extern "C" {
#include "platform/paths.h"
}

#define NW_DEBUG_ITEMS 96

typedef enum NwDebugKind {
    NW_DEBUG_PANEL,
    NW_DEBUG_TOGGLE,
    NW_DEBUG_ACTION,
    NW_DEBUG_SECTION,
} NwDebugKind;

typedef struct NwDebugItem {
    NwDebugKind kind;
    const char *menu, *label;
    NwDebugFn fn;
    void *user;
    bool open;
    bool placed;
    bool focus;
    bool *value;
    SDL_Scancode key;
} NwDebugItem;

static struct {
    bool init;
    bool shown;
    char *root;
    NwDebugItem items[NW_DEBUG_ITEMS];
    uint32_t nitems;
    uint32_t placed;
    const char *prompt_title;
    NwDebugPromptFn prompt;
    void *prompt_user;
    uint32_t prompts;
} nw_debug;

static NwDebugItem *nw_debug_add(NwDebugKind kind, const char *menu, const char *label)
{
    SDL_assert(nw_debug.nitems < NW_DEBUG_ITEMS);
    if (nw_debug.nitems == NW_DEBUG_ITEMS) {
        return NULL;
    }
    NwDebugItem *item = &nw_debug.items[nw_debug.nitems++];
    *item = NwDebugItem{ kind, menu, label, NULL, NULL, false, false, false, NULL, SDL_SCANCODE_UNKNOWN };
    return item;
}

void nw_debug_panel(const char *menu, const char *title, NwDebugFn draw, void *user, bool open)
{
    NwDebugItem *item = nw_debug_add(NW_DEBUG_PANEL, menu, title);
    if (item) {
        item->fn = draw;
        item->user = user;
        item->open = open;
    }
}

void nw_debug_panel_key(const char *menu, const char *title, SDL_Scancode key, NwDebugFn draw, void *user)
{
    NwDebugItem *item = nw_debug_add(NW_DEBUG_PANEL, menu, title);
    if (item) {
        item->fn = draw;
        item->user = user;
        item->key = key;
    }
}

void nw_debug_toggle(const char *menu, const char *label, bool *value)
{
    NwDebugItem *item = nw_debug_add(NW_DEBUG_TOGGLE, menu, label);
    if (item) {
        item->value = value;
    }
}

void nw_debug_section(const char *menu, const char *label)
{
    nw_debug_add(NW_DEBUG_SECTION, menu, label);
}

void nw_debug_action(const char *menu, const char *label, SDL_Scancode key, NwDebugFn run, void *user)
{
    NwDebugItem *item = nw_debug_add(NW_DEBUG_ACTION, menu, label);
    if (item) {
        item->fn = run;
        item->user = user;
        item->key = key;
    }
}

void nw_debug_prompt(const char *title, NwDebugPromptFn draw, void *user)
{
    if (!nw_debug.init) {
        return;
    }
    nw_debug.prompt_title = title;
    nw_debug.prompt = draw;
    nw_debug.prompt_user = user;
    nw_debug.prompts++;
    if (!nw_debug.shown) {
        ImGui::GetIO().ClearInputKeys();
        ImGui::GetIO().ClearInputMouse();
    }
}

char *nw_debug_file(const char *folder, const char *ext)
{
    char *dir = nw_debug.root ? nw_paths_dir(nw_debug.root, folder, true) : NULL;
    char *path = NULL;
    SDL_Time now;
    SDL_DateTime t;
    if (dir && SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &t, true)) {
        SDL_asprintf(&path, "%s%04d%02d%02d-%02d%02d%02d-%03d.%s", dir, t.year, t.month, t.day, t.hour, t.minute,
                     t.second, t.nanosecond / 1000000, ext);
    }
    SDL_free(dir);
    return path;
}

void nw_debug_text(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
    ImGui::TextV(fmt, ap);
    ImGui::PopTextWrapPos();
    va_end(ap);
}

void nw_debug_tooltip(const char *text)
{
    ImGui::SetItemTooltip("%s", text);
}

void nw_debug_label(const char *text)
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
}

bool nw_debug_button(const char *label)
{
    return ImGui::Button(label);
}

void nw_debug_enable_begin(bool enabled)
{
    ImGui::BeginDisabled(!enabled);
}

void nw_debug_enable_end(void)
{
    ImGui::EndDisabled();
}

bool nw_debug_checkbox(const char *label, bool *value)
{
    return ImGui::Checkbox(label, value);
}

void nw_debug_indent(bool in)
{
    if (in) {
        ImGui::Indent();
    } else {
        ImGui::Unindent();
    }
}

void nw_debug_same_line(float column)
{
    ImGui::SameLine(column * ImGui::GetFontSize());
}

bool nw_debug_slider(const char *label, float *value, float lo, float hi, bool log)
{
    return ImGui::SliderFloat(label, value, lo, hi, "%.3g", log ? ImGuiSliderFlags_Logarithmic : 0);
}

bool nw_debug_slider_int(const char *label, int *value, int lo, int hi)
{
    return ImGui::SliderInt(label, value, lo, hi, "%d", ImGuiSliderFlags_AlwaysClamp);
}

bool nw_debug_slider_percent(const char *label, int *value, int lo, int hi)
{
    return ImGui::SliderInt(label, value, lo, hi, "%d %%", ImGuiSliderFlags_AlwaysClamp);
}

bool nw_debug_combo(const char *label, int *index, const char *const *items, int count)
{
    return ImGui::Combo(label, index, items, count);
}

bool nw_debug_filter(const char *hint, char *buf, size_t size)
{
    ImGui::PushID(hint);
    ImGui::SetNextItemWidth(-FLT_MIN);
    bool changed = ImGui::InputTextWithHint("##filter", hint, buf, size);
    ImGui::PopID();
    return changed;
}

bool nw_debug_input(const char *label, char *buf, size_t size)
{
    return ImGui::InputText(label, buf, size);
}

void nw_debug_list_begin(const char *id, int rows)
{
    float height = ImGui::GetTextLineHeightWithSpacing() * (float)rows + ImGui::GetStyle().WindowPadding.y * 2;
    ImGui::BeginChild(id, ImVec2(ImGui::GetFontSize() * 20, height), ImGuiChildFlags_Borders);
}

void nw_debug_list_sized(const char *id, int rows, float width)
{
    float height = ImGui::GetFrameHeightWithSpacing() * (float)rows + ImGui::GetStyle().WindowPadding.y * 2;
    ImGui::BeginChild(id, ImVec2(ImGui::GetFontSize() * width, height), ImGuiChildFlags_Borders);
}

void nw_debug_list_end(void)
{
    ImGui::EndChild();
}

void nw_debug_heading(const char *text)
{
    ImGui::SeparatorText(text);
}

bool nw_debug_selectable(const char *label, bool selected)
{
    return ImGui::Selectable(label, selected);
}

bool nw_debug_tree(const char *label, const char *note, bool highlight, bool open)
{
    if (open) {
        ImGui::SetNextItemOpen(true);
        ImGui::SetScrollHereY();
    }
    float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth;
    bool shown = ImGui::TreeNodeEx(label, highlight ? flags | ImGuiTreeNodeFlags_Selected : flags);
    if (note && *note) {
        ImGui::SameLine(right - ImGui::CalcTextSize(note).x);
        ImGui::TextDisabled("%s", note);
    }
    return shown;
}

void nw_debug_tree_end(void)
{
    ImGui::TreePop();
}

void nw_debug_warning(const char *text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.76f, 0.3f, 1.0f));
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

static bool nw_debug_under(const char *menu, const char *path, size_t len)
{
    return len == 0 || (SDL_strncmp(menu, path, len) == 0 && (menu[len] == '\0' || menu[len] == '/'));
}

static void nw_debug_menu_item(NwDebugItem *item)
{
    if (item->kind == NW_DEBUG_SECTION) {
        ImGui::SeparatorText(item->label);
    } else if (item->kind == NW_DEBUG_TOGGLE) {
        ImGui::Checkbox(item->label, item->value);
    } else if (item->kind == NW_DEBUG_PANEL) {
        char label[80];
        SDL_snprintf(label, sizeof(label), "%s...", item->label);
        if (ImGui::MenuItem(label, item->key ? SDL_GetScancodeName(item->key) : NULL)) {
            item->open = item->focus = true;
        }
    } else if (ImGui::MenuItem(item->label, item->key ? SDL_GetScancodeName(item->key) : NULL)) {
        item->fn(item->user);
    }
}

static void nw_debug_menu(const char *path, size_t len)
{
    for (uint32_t i = 0; i < nw_debug.nitems; i++) {
        NwDebugItem *item = &nw_debug.items[i];
        if (!nw_debug_under(item->menu, path, len)) {
            continue;
        }
        if (len && item->menu[len] == '\0') {
            nw_debug_menu_item(item);
            continue;
        }
        const char *name = item->menu + (len ? len + 1 : 0);
        const char *end = SDL_strchr(name, '/');
        size_t n = end ? (size_t)(end - name) : SDL_strlen(name), sub = (size_t)(name - item->menu) + n;
        bool first = true;
        for (uint32_t j = 0; j < i && first; j++) {
            first = !nw_debug_under(nw_debug.items[j].menu, item->menu, sub);
        }
        char label[64];
        SDL_strlcpy(label, name, SDL_min(n + 1, sizeof(label)));
        if (!first) {
            continue;
        }
        if (ImGui::BeginMenu(label)) {
            nw_debug_menu(item->menu, sub);
            ImGui::EndMenu();
        }
    }
}

static void nw_debug_panels(void)
{
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    float margin = ImGui::GetStyle().WindowPadding.x, step = ImGui::GetFrameHeight() * 1.5f;
    ImVec2 lo = vp->WorkPos, hi(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y);
    ImVec2 room(SDL_max(vp->WorkSize.x - 2 * margin, step), SDL_max(vp->WorkSize.y - 2 * margin, step));
    uint32_t rows = SDL_max((uint32_t)(room.y / 3 / step), 1u);
    for (uint32_t i = 0; i < nw_debug.nitems; i++) {
        NwDebugItem *item = &nw_debug.items[i];
        if (item->kind != NW_DEBUG_PANEL || !item->open) {
            continue;
        }
        char name[128];
        SDL_snprintf(name, sizeof(name), "%s###%s/%s", item->label, item->menu, item->label);
        if (!item->placed) {
            uint32_t k = nw_debug.placed++;
            float x = step * (float)(k % rows + k / rows * 4), y = step * (float)(k % rows);
            ImGui::SetNextWindowPos(ImVec2(lo.x + margin + x, lo.y + margin + y));
            item->placed = true;
        }
        if (item->focus) {
            ImGui::SetNextWindowFocus();
            item->focus = false;
        }
        ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), room);
        bool shown = ImGui::Begin(name, &item->open, ImGuiWindowFlags_AlwaysAutoResize);
        ImVec2 pos = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
        ImVec2 fit(SDL_max(SDL_min(pos.x, hi.x - size.x), lo.x), SDL_max(SDL_min(pos.y, hi.y - size.y), lo.y));
        if (fit.x != pos.x || fit.y != pos.y) {
            ImGui::SetWindowPos(fit);
        }
        if (shown) {
            ImGui::PushItemWidth(ImGui::GetFontSize() * 12.0f);
            item->fn(item->user);
            ImGui::PopItemWidth();
        }
        ImGui::End();
    }
}

static void nw_debug_set_shown(bool shown)
{
    nw_debug.shown = shown;
    ImGui::GetIO().ClearInputKeys();
    ImGui::GetIO().ClearInputMouse();
}

static void nw_debug_key_panel(NwDebugItem *panel)
{
    panel->open = !nw_debug.shown || !panel->open;
    bool other = false;
    for (uint32_t i = 0; i < nw_debug.nitems; i++) {
        other = other || (nw_debug.items[i].kind == NW_DEBUG_PANEL && nw_debug.items[i].open);
    }
    if (panel->open != nw_debug.shown && (panel->open || !other)) {
        nw_debug_set_shown(panel->open);
    }
}

bool nw_debug_init(NwPlatform *p, const char *data_root)
{
    if (!nw_ui_init(p, true)) {
        return false;
    }
    nw_debug.root = SDL_strdup(data_root);
    /* Mouse only: the keyboard and the pad are the game's. */
    ImGui::GetIO().ConfigFlags &= ~(ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad);
    nw_debug.init = true;
    return true;
}

void nw_debug_shutdown(void)
{
    if (nw_debug.init) {
        nw_ui_shutdown();
    }
    SDL_free(nw_debug.root);
    nw_debug.root = NULL;
    nw_debug.init = false;
    nw_debug.shown = false;
    nw_debug.nitems = 0;
    nw_debug.placed = 0;
    nw_debug.prompt = NULL;
}

bool nw_debug_event(const SDL_Event *e)
{
    if (!nw_debug.init) {
        return false;
    }
    if (e->type == SDL_EVENT_KEY_DOWN && e->key.scancode == SDL_SCANCODE_F1) {
        if (!e->key.repeat) {
            nw_debug_set_shown(!nw_debug.shown);
        }
        return true;
    }
    for (uint32_t i = 0; e->type == SDL_EVENT_KEY_DOWN && i < nw_debug.nitems; i++) {
        NwDebugItem *item = &nw_debug.items[i];
        if (item->kind == NW_DEBUG_ACTION && item->key && item->key == e->key.scancode) {
            if (!e->key.repeat) {
                item->fn(item->user);
            }
            return true;
        }
        if (item->kind == NW_DEBUG_PANEL && item->key && item->key == e->key.scancode) {
            if (!e->key.repeat) {
                nw_debug_key_panel(item);
            }
            return true;
        }
    }
    /* Hidden, no ImGui frame drains its input queue. */
    if (!nw_debug.shown && !nw_debug.prompt) {
        if (e->type >= SDL_EVENT_WINDOW_FIRST && e->type <= SDL_EVENT_WINDOW_LAST) {
            nw_ui_event(e);
        }
        return false;
    }
    nw_ui_event(e);
    const ImGuiIO &io = ImGui::GetIO();
    switch (e->type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
        return io.WantCaptureMouse;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
        return io.WantCaptureKeyboard;
    default:
        return false;
    }
}

bool nw_debug_wants_keyboard(void)
{
    return (nw_debug.shown || nw_debug.prompt) && ImGui::GetIO().WantCaptureKeyboard;
}

void nw_debug_show(bool shown)
{
    nw_debug.shown = shown;
}

static void nw_debug_prompt_frame(void)
{
    const char *title = nw_debug.prompt_title;
    if (!ImGui::IsPopupOpen(title)) {
        ImGui::OpenPopup(title);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        uint32_t asked = nw_debug.prompts;
        if (!nw_debug.prompt(nw_debug.prompt_user)) {
            ImGui::CloseCurrentPopup();
            if (asked == nw_debug.prompts) {
                nw_debug.prompt = NULL;
            }
        }
        ImGui::EndPopup();
    }
}

void nw_debug_frame(void)
{
    if (!nw_debug.shown && !nw_debug.prompt) {
        return;
    }
    nw_ui_begin();
    if (nw_debug.shown && ImGui::BeginMainMenuBar()) {
        char rate[32];
        SDL_snprintf(rate, sizeof(rate), "%.0f fps", ImGui::GetIO().Framerate);
        ImGui::TextDisabled(NW_APP_NAME);
        nw_debug_menu("", 0);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(rate).x);
        ImGui::TextUnformatted(rate);
        ImGui::EndMainMenuBar();
    }
    if (nw_debug.shown) {
        nw_debug_panels();
    }
    if (nw_debug.prompt) {
        nw_debug_prompt_frame();
    }
    nw_ui_end();
}
