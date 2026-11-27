#pragma once
#include <functional>
#include <ios>
#include "imgui.h"
#include "imgui_internal.h"
#include "implot.h"
#include "imgui_memory_editor.h"
#include "locals.hpp"   // pulls in nd_types.hpp, dl_types.hpp
#include "ufuncs.hpp"
#include "widgets.hpp"
#include "db_cache.hpp"
#include "dl_cache.hpp"
#include "lv_cache.hpp"
#include "logger.hpp"
#include "ems_idb.hpp"

// NDContext: the NoDOM render engine, built on top of Dear ImGui and Emscripten.
// NDContext is coded as portable C++ with two targets: Emscripten (ems) running in 
// Chrome and Win32. Because the two platforms differ some key abstractions
// are in play...
// json_cache.hpp: JSON is the format for data and layout. On win32 we use 
// nlohmann::json, and on ems emscripten::val. json_cache.hpp uses template
// functions to bridge the difference, keeping the code here identical.
// websock.hpp: on win32 we use websocketpp, and on ems we use the ems 
// wesock API. See emscripten/websocket.h and 
// https://gist.github.com/nus/564e9e57e4c107faa1a45b8332c265b9
static constexpr int MAX_ID_COUNT{ 256 };
static constexpr int ND_MAX_COMBO_LIST{ 16 };

struct GLFWwindow;

#ifdef __EMSCRIPTEN__

EM_JS(void, exec_js_action_sync, (int raw_fn_inx, emscripten::EM_VAL data_handle,
    emscripten::EM_VAL rv_handle), {
    // use DLC::js_func_entity_map to get EntityInx for func, then raw_inx
    var data_cache = Emval.toValue(data_handle);
    var rv = Emval.toValue(rv_handle);
    var func_array = Module["nodom_functions"];
    func_array[raw_fn_inx](data_cache, rv);
    rv["query_id"] = raw_fn_inx;
    on_db_result(rv);
});

#endif

// NDContext: stack based rendering
// Utility funcs above if they're too specific to rendering
// to go in nd_utils, NDContext itself below, with all inline
// templated impl. 

// array of each possible show stopping critical error
// critical defn: not so bad it causes exit() or abort()
// bad enough to make rendering impossible
using CritArray = std::array<std::string, Critical::EndCritical>;

template <typename JSON, typename DB, typename MKT>
class NDContext {
private:
    DB&                     bulk;           // DB bulk cache
    MKT&                    live;
    JSON                    layout;         // layout and data are fetched by websock
    JSON                    data;
    JSON                    return_value;   // return value from FunctionAsync
    std::deque<WidgetPtr>   stack;          // render stack
    std::deque<WidgetPtr>   changed;        // list of widgets needing end_render_cycle() notify_server() invocation 
    DataLayCache<JSON>      data_lay_cache; // DLC

    UintVec                 dirty_int_ref_vec;  // memoization of deferred notify_server() changes
    UintVec                 dirty_int_addr_vec; // one pair of vecs for each atomic cache type
    UintVec                 dirty_dbl_ref_vec;  // NB an array change is a change to one elem, which is atomic!
    UintVec                 dirty_dbl_addr_vec; // each changed atomic is represented by addr and ref inxs
    UintVec                 dirty_bool_ref_vec; // which enable lookup via DLC::address_map and DLC::data_ref_map
    UintVec                 dirty_bool_addr_vec;
    UintVec                 dirty_date_ref_vec;
    UintVec                 dirty_date_addr_vec;
    UintVec                 dirty_str_ref_vec;
    UintVec                 dirty_str_addr_vec;

    // latest critical error state raised, and array of crit err
    // msgs to show in Home
    Critical            show_stopper{ Clear };
    CritArray           critical_messages;  // dflt init, dflt ctor for elems

    // initial data and layout possibly provided via argc, argv
    // we keep the websock downloaded data & layout in real_data
    // and real_layout so we can so the parse and write to 
    // JSON data & layout in one shot. We do not want JSON
    // data & layout to be a mix of real and init.
    std::string         app_key_s;
    std::string         ini_path;
    std::string         init_data_s;
    std::string         init_layout_s;
    JSON                real_data;
    JSON                real_layout;
    bool                data_loaded{ true };
    bool                layout_loaded{ true };

    std::string         server_url;

    // manage down logging by tracking misconfiged queries that throw
    // BAD_HANDLE_FAIL, especially for browser console log
    std::map<std::string, uint32_t>   bad_handle_map;
    int bad_handle_sum{ 0 };

    // action_dispatch is called while rendering, and may change
    // the size of the render stack. In the imgui-jswt fork [1] JS allowed
    // us do that in the root render() method. But in C++ we use an STL
    // iterator in the root render method, and that segfaults.
    // So in C++ we have pending pushes done outside the render stack walk.
    // [1] https://github.com/osullivj/imgui-jswt
    std::deque<EntityInx>       pending_pushes;
    std::deque<RenderMethod>    pending_pops;
    std::deque<PendingAction>   pending_actions;
    // In flight action sequences. Key is query_id, not query_id.event
    struct InFlight {
        InFlight() {}
        InFlight(ActionVec* avec, int i, EventInx n, EntityInx eid)
            :sequence(avec), inx(i), next(n), entity_id(eid) { }

        ActionVec*  sequence;
        int         inx{ 0 };
        EventInx    next;
        EntityInx   entity_id;   // updated by action_execute()
    };                          // to reflect last execed NDAction
    std::list<InFlight> in_flight_list;

    EntityInx   ninx_GUI;
    EntityInx   ninx_Websock;
    EntityInx   ninx_DuckDB;
    EntityInx   ninx_FooterDBButton;
    EntityInx   ninx_FooterDLCButton;

    EventInx    einx_WebSockConnectionFailed;   // CST::SubSysEvent
    EventInx    einx_Online;                    // CST::SubSysEvent
    EventInx    einx_CacheLoaded;               // CST::SubSysEvent
    EventInx    einx_Click;                     // CST::WidgetEvent
    EventInx    einx_Menu;                      // CST::WidgetEvent
    EventInx    einx_Command;                   // CST::DBEvent
    EventInx    einx_CommandResult;             // CST::DBEvent
    EventInx    einx_Query;                     // CST::DBEvent
    EventInx    einx_QueryResult;               // CST::DBEvent
    EventInx    einx_BatchRequest;              // CST::DBEvent
    EventInx    einx_BatchResponse;             // CST::DBEvent
    EventInx    einx_FunctionSync;              // CST::SubSysEvent
    EventInx    einx_FunctionAsync;             // CST::SubSysEvent
    EventInx    einx_FunctionResult;            // CST::SubSysEvent
    EventInx    einx_LiveRequest;               // CST::SubSysEvent
    EventInx    einx_LiveResponse;              // CST::SubSysEvent
    EventInx    einx_LiveUpdate;                // CST::SubSysEvent
    EventInx    einx_Invalid;                   // !init->OH_FECK


    bool  footer_show_db{ false };
    bool  footer_show_fps{ false };
    bool  footer_show_demo{ false };
    bool  footer_show_id_stack{ false };

    bool  footer_show_font_scale{ false };
    bool  footer_show_style{ false };
    bool  footer_show_dlc{ false };

    int   style_coloring{ StyleColor::Dark };   // match im_start StyleColorsDark()
    bool  show_demo{ false };
    bool  show_id_stack{ false };
    bool  show_memory{ false};
    bool  show_metrics{ false };

    // colours: https://www.w3schools.com/colors/colors_picker.asp
    ImColor red;    // ImGui.COL32(255, 51, 0);
    ImColor green;  // ImGui.COL32(102, 153, 0);
    ImColor amber;  // ImGui.COL32(255, 153, 0);
    ImColor db_status_color;

    const ImVec4    vec4z{ 0.0, 0.0, 0.0, 0.0 };
    const ImVec2    vec2z{ 0.0, 0.0 };
    ImVec2          vec2;

    std::map<std::string, ImFont*>  font_map;
    std::uint32_t font_push_count = 0;
    std::uint32_t font_pop_count = 0;
    std::uint32_t render_count = 0;
    std::deque<StrInx> bad_font_pushes;

    VSFunc ws_send = nullptr;  // ref to NDWebSockClient::send
    VVFunc msg_pump = nullptr;
    GLFWwindow* glfw_window = nullptr;

    StringVec   js_func_names;
    // Buffers for err msg fmt, labels, dates...
    char string_buffer[STR_BUF_LEN];
    char date_buffer[STR_BUF_LEN];
    // "local variable": normally method locals,
    // but we want to minimise stack thrashing
    fmt::format_to_n_result<char*> fmt_result;
    DatePickerLocals    dp_vars;
    SpinnerLocals       sp_vars;
    ShadedPlotLocals    sh_pl_vars;
    ShadedPlotLocals    pl_cv_vars;
    PlotHoverLocals     pl_hv_vars;
    TextAreaLocals      txt_area_vars;
    ComboLocals         combo_vars;
    LiveTableLocals     live_tbl_vars;
    BeginChildLocals    bg_ch_vars;
    EndRenderLocals     er_vars;
    SummaryTableLocals  smry_tbl_vars;
    BulkTableLocals     bulk_tbl_vars;
    MenuPopLocals       menu_pop_vars;
    MemEditLocals       mem_edit_vars;
    LivePxPlotLocals    live_px_plot_vars;
    StringVec           ld_ticker_list;
    StringVec           query_id_list;
    QueryCEDataRefMap   query_export_map;
    Memo                mem_edit_memo;

#ifdef __EMSCRIPTEN__
    IDBFileWriter       ini_writer;
    IDBFileCachePtr     ini_cache_ptr;
    StringVec           ini_list;
#endif

    struct LocalFont {
        inline static VVFunc pop_func{nullptr};
        inline static WCSCSFunc push_func{nullptr};
        LocalFont() = delete;
        LocalFont(const LocalFont&) = delete;
        LocalFont(WidgetPtr w, CacheSpecifier cs_font_name, CacheSpecifier cs_font_size) {
            push_func(w, cs_font_name, cs_font_size);
        }
        ~LocalFont() { pop_func(); }
    };
public:
    NDContext(DB& s, MKT& m, const std::string& app_key, const std::string& ipath, 
                                const char* idata = nullptr, const char* ilayout = nullptr)
        :bulk(s), live(m), app_key_s(app_key), ini_path(ipath),
        init_data_s(idata?idata:Static::init_data_cs),
        init_layout_s(ilayout?ilayout:Static::init_layout_cs),
        red{ 255, 51, 0 },
        green{ 102, 153, 0 },
        amber{ 255, 153, 0 }
    {
        // avoid firing std::string ctor in live_dispatch()
        ld_ticker_list.reserve(MAX_TICKERS_LEN);

        // init status is not connected
        db_status_color = red;

        // cp lambdas into LocalFont statics
        LocalFont::push_func = [&](WidgetPtr w, CacheSpecifier nm, CacheSpecifier sz) {push_font(w, nm, sz); };
        LocalFont::pop_func = [&]() {pop_font(); };

        NDConfig<JSON>& cfg{ NDConfig<JSON>::get_instance() };
        cfg.get_value(Static::server_url_cs, server_url);

#ifdef __EMSCRIPTEN__
        ini_writer.file_name = app_key_s + "_layout.ini";
        ini_list.push_back(ini_writer.file_name);
        ini_cache_ptr.reset(new IDBFileCache(
            [](ImGuiIO& io, void* f, int sz)->char* {
                return LoadIniFromMem((char*)f, sz);
            },
            [](const std::string& n, void* f) {},
            ini_list
        ));
#endif
    }

    void initialize() {
        const char* method = "NDContext::initialize: ";
        // NDContext ctor is fired before im_start initializes imgui. Some
        // init tasks require imgui to be initialized; we do those here and
        // are invoked on the 1st render cycle
        // 
        // glfwSwapInterval invokes _emscripten_set_main_loop_timing, which
        // throws if main the main loop hasn't been started by emscripten_set_main_loop[_arg]
        // Not an issue for Breadboard, but it is an EMS break
        glfwSwapInterval(1);

        // websock download of data and layout won't have happened yet,
        // so check if ctor was given init_data/layout splash screen
        if (!init_data_s.empty() && !init_layout_s.empty()) {   // both or neither
            data = JParse<JSON>(init_data_s);
            layout = JParse<JSON>(init_layout_s);
            NDLogger::cout() << method << "ARGV..." << std::endl;
        }
        else {
            data = JParse<JSON>(Static::init_data_cs);
            layout = JParse<JSON>(Static::init_layout_cs);
            NDLogger::cout() << method << "HARDWIRED..." << std::endl;
        }
        NDLogger::cout() << method << "init_data: " << JPrettyPrint(data) << std::endl;
        NDLogger::cout() << method << "init_layout: " << JPrettyPrint(layout) << std::endl;

        // fire post processing of init layout and data
        // NB this will be repeated when real layout and data arrive via websock
        data_lay_cache.on_json(data, layout, [&](){ on_dlc_init(); });

        // init the ret val
        return_value = JParse<JSON>(Static::function_result_obj_cs);
    }

    void on_dlc_init() {
        // DataLayCache on_json() has processed data and layout. Now we add
        // Entity and Event indices for our action_dispatch() impl.

        // First EntityIDs for subsystem events from GUI or Websock
        ninx_GUI = data_lay_cache.template get_string_index<CIT::EntityID>(Static::gui_cs, CST::SubSysID);
        ninx_Websock = data_lay_cache.template get_string_index<CIT::EntityID>(Static::websock_cs, CST::SubSysID);
        ninx_DuckDB = data_lay_cache.template get_string_index<CIT::EntityID>(Static::duck_db_cs, CST::SubSysID);

        // EntityIDs for predefined widgets like LoadingModal
        ninx_FooterDBButton = data_lay_cache.template get_string_index<CIT::EntityID>(Static::i_am_footer_db_button_cs, CST::WidgetID);
        ninx_FooterDLCButton = data_lay_cache.template get_string_index<CIT::EntityID>(Static::i_am_footer_dlc_button_cs, CST::WidgetID);

        // Events: subsys
        einx_WebSockConnectionFailed = data_lay_cache.template get_string_index<CIT::Event>(
                                        CriticalToString(WebSockConnectionFailed), CST::SubSysEvent);
        einx_Online = data_lay_cache.template get_string_index<CIT::Event>(Static::online_cs, CST::SubSysEvent);
        einx_CacheLoaded = data_lay_cache.template get_string_index<CIT::Event>(Static::cache_loaded_cs, CST::SubSysEvent);

        // Events: widget
        einx_Click = data_lay_cache.template get_string_index<CIT::Event>(Static::click_cs, CST::WidgetEvent);
        einx_Menu = data_lay_cache.template get_string_index<CIT::Event>(Static::Menu_cs, CST::WidgetEvent);

        // Events: DB
        einx_Command = data_lay_cache.template get_string_index<CIT::Event>(Static::command_cs, CST::DBEvent);
        einx_CommandResult = data_lay_cache.template get_string_index<CIT::Event>(Static::command_result_cs, CST::DBEvent);
        einx_Query = data_lay_cache.template get_string_index<CIT::Event>(Static::query_cs, CST::DBEvent);
        einx_QueryResult = data_lay_cache.template get_string_index<CIT::Event>(Static::query_result_cs, CST::DBEvent);
        einx_BatchRequest = data_lay_cache.template get_string_index<CIT::Event>(Static::batch_request_cs, CST::DBEvent);
        einx_BatchResponse = data_lay_cache.template get_string_index<CIT::Event>(Static::batch_response_cs, CST::DBEvent);
        // Function events, piggybacked on DB event sys
        einx_FunctionSync = data_lay_cache.template get_string_index<CIT::Event>(Static::function_sync_cs, CST::SubSysEvent);
        einx_FunctionAsync = data_lay_cache.template get_string_index<CIT::Event>(Static::function_async_cs, CST::SubSysEvent);
        einx_FunctionResult = data_lay_cache.template get_string_index<CIT::Event>(Static::function_result_cs, CST::SubSysEvent);
        // Live events, piggybacked on DB event sys
        einx_LiveRequest = data_lay_cache.template get_string_index<CIT::Event>(Static::live_request_cs, CST::SubSysEvent);
        einx_LiveResponse = data_lay_cache.template get_string_index<CIT::Event>(Static::live_response_cs, CST::SubSysEvent);
        einx_LiveUpdate = data_lay_cache.template get_string_index<CIT::Event>(Static::live_update_cs, CST::SubSysEvent);

        // Has data.imports specified any bulk exports?
        data_lay_cache.get_query_ids(query_id_list);
        for (auto qidit = query_id_list.begin(); qidit != query_id_list.end(); ++qidit) {
            std::string query_id{ *qidit };
            CENameMap& export_map{ data_lay_cache.get_exports(query_id) };
            CEDataRefMap& ce_data_ref_map{ query_export_map[query_id] };
            for (auto emit = export_map.begin(); emit != export_map.end(); ++emit) {
                CacheExport ce{ emit->first };
                std::string dlc_name{ emit->second };
                bulk.add_export(*qidit, emit->first);

                // Yes, we're memoizing raw DataRef ptrs here. That's
                // OK as they're not NDF stack local transitories, they've
                // all been created by DLC::on_data() or on_layout()
                // so have process lifetime.
                AddrInx ainx = data_lay_cache.get_addr_inx(dlc_name);
                DataRef* data_ref = data_lay_cache.get_data_ref(ainx);
                assert(data_ref != nullptr);
                ce_data_ref_map[ce] = data_ref;
            }
        }
        data_lay_cache.report_cache_state();
        size_t dlc_error_count = data_lay_cache.error_count();
        if (dlc_error_count > 0) {
            data_lay_cache.report_cache_errors();
        }
        else {
            // init the render stack
            stack.clear();
            stack.push_back(data_lay_cache.get_home());
#ifdef __EMSCRIPTEN__
            // Now we have the real layout in browser,
            // and not init layout, load persisted layout details...
            ini_cache_ptr->next();
#else
            // Now we have the real layout on win32,
            // start the DB thread
            bulk.start_db_thread();
#endif
        }
    }

    EventType next_event(EventType dbet) {
        switch (dbet) {
        case etCommand:
            return etCommandResult;
        case etQuery:
            return etQueryResult;
        case etBatchRequest:
            return etBatchResponse;
        case etFunctionAsync:
            return etFunctionResult;
        case etFunctionSync:    // synchronous, so no completion event
        default:
            return etEndEventTypes;
        }
    }

    EventInx event_type_to_event_inx(EventType et) {
        switch (et) {
        case etCommand:
            return einx_Command;
        case etCommandResult:
            return einx_CommandResult;
        case etQuery:
            return einx_Query;
        case etQueryResult:
            return einx_QueryResult;
        case etBatchRequest:
            return einx_BatchRequest;
        case etBatchResponse:
            return einx_BatchResponse;
        case etFunctionSync:
            return einx_FunctionSync;
        case etFunctionAsync:
            return einx_FunctionAsync;
        case etFunctionResult:
            return einx_FunctionResult;
        default:
            return etEndEventTypes;
        }
    }

    // Helpers and accessors
    GLFWwindow* get_glfw_window() { return glfw_window; }
    void        set_glfw_window(GLFWwindow* w) { glfw_window = w; }

    const char* get_ini_path() { return ini_path.empty() ? nullptr : ini_path.c_str(); }
    int* get_style_coloring() { return &style_coloring; }

    bool        cache_is_loaded() { return data_loaded && layout_loaded; }

    void set_critical(Critical error_code) {
        show_stopper = error_code;
        switch (error_code) {
        case WebSockConnectionFailed:
            pending_actions.push_back({ ninx_Websock, einx_WebSockConnectionFailed });
            break;
        case Clear:
        case EndCritical:
            break;  // TODO
        }
    }

    // invoked by main loop
    void render() {
        pix_begin_render(render_count);
        start_render_cycle();

        // address pending pops first: maintaining ordering by working from front to back
        // as that is the order they would land on the stack if not pushed during rendering
        while (!pending_pops.empty()) {
            pop_widget(pending_pops.front());
            pending_pops.pop_front();
        }
        // drain pending_pushes onto the render stack, maintaining
        // the stack order we would have had if the push had
        // happended intra-render. JOS 2025-01-31
        while (!pending_pushes.empty()) {
            push_widget(data_lay_cache.get_pushable(pending_pushes.front()));
            pending_pushes.pop_front();
        }

        // This loop used to break if we raised a modal as changing stack state
        // while this iter is live segfaults. JS lets us get away with that in 
        // main.ts:render (imgui-js based Typescript NDContext).
        // That's why modals are dealt with by pending_pushes/pops so they can
        // push/pop outside the context of the loop below. JOS 2025-01-31
        // And we avoid live iterators so far down the stack too...
        int stack_length = (int)stack.size();
        for (int inx = 0; inx < stack_length; inx++) {
            dispatch_render(stack[inx]);
        }
        pix_end_event();
        end_render_cycle();
    }

    void start_render_cycle() {
        const static char* method = "NDContext::start_render_cycle: ";

        if (render_count == 0) {
            // Do the WebGL subsys init; this is genuinely once per
            // process lifetime, and not once per DLC::on_json()
            initialize();
        }

        // Zero the font push/pop counts before rendering. This
        // enables us to detect lopsided push/pop sequences after
        // all widgets have rendered.
        font_push_count = 0;
        font_pop_count = 0;
        bad_font_pushes.clear();

        if (pending_pops.size() || pending_pushes.size()) {
            NDLogger::cout() << method << "PPOPS(" << pending_pops.size() << ") PPUSHS(" << pending_pushes.size()
                << ")" << std::endl;
        }
    }

    void end_render_cycle() {
        const static char* method = "NDContext::end_render_cycle: ";

        pix_begin_post_render(render_count);

        if (render_count == 0) {
            action_dispatch(ninx_GUI, einx_Online);
        }

        if (font_push_count != font_pop_count) {
            NDLogger::cerr() << method << "font_push_count: " << font_push_count
                << ", font_pop_count: " << font_pop_count << std::endl;
        }
        render_count++;

        // update the live cache up and down counts
        live.records.on_end_render_cycle();

        // Did any widget post a change to underlying data?
        // NB widgets may compose many pieces of data, but
        // they can only change one!
        if (!changed.empty()) {
            for (auto chit = changed.begin(); chit != changed.end(); ++chit) {
                WidgetPtr w{ *chit };
                switch (w->rname) {
                case Combo:
                case InputInt:
                    er_vars.old_int = w->old_int.back();
                    er_vars.new_int = data_lay_cache.get_int_value(IntInx(w->changed->ref_inx));
                    notify_server(w->changed, er_vars.old_int, er_vars.new_int);
                    w->old_int.clear();
                    er_vars.old_int = 0;
                    er_vars.new_int = nullptr;
                    dirty_int_ref_vec.push_back(w->changed->ref_inx);
                    dirty_int_addr_vec.push_back(w->changed->addr_inx());
                    w->changed = nullptr;
                    break;
                case InputDouble:
                    er_vars.old_double = w->old_double.back();
                    er_vars.new_double = data_lay_cache.get_double_value(DoubleInx(w->changed->ref_inx));
                    notify_server(w->changed, er_vars.old_double, er_vars.new_double);
                    w->old_double.clear();
                    er_vars.old_double = 0.0;
                    er_vars.new_int = nullptr;
                    dirty_dbl_ref_vec.push_back(w->changed->ref_inx);
                    dirty_dbl_addr_vec.push_back(w->changed->addr_inx());
                    w->changed = nullptr;
                    break;
                case InputString:
                case InputTextArea:
                    notify_server(w->changed, w->old_buffer, w->buffer);
                    w->clear_buffer();
                    dirty_str_ref_vec.push_back(w->changed->ref_inx);
                    dirty_str_addr_vec.push_back(w->changed->addr_inx());
                    w->changed = nullptr;
                    break;
                case Checkbox:
                    er_vars.old_bool = w->old_bool.back();
                    er_vars.new_bool = data_lay_cache.get_bool_value(BoolInx(w->changed->ref_inx));
                    notify_server(w->changed, er_vars.old_bool, er_vars.new_bool);
                    w->old_bool.clear();
                    er_vars.old_bool = false;
                    er_vars.new_bool = nullptr;
                    dirty_bool_ref_vec.push_back(w->changed->ref_inx);
                    dirty_bool_addr_vec.push_back(w->changed->addr_inx());
                    w->changed = nullptr;
                    break;
                case DatePicker:
                    er_vars.old_date[2] = w->old_int.back();
                    w->old_int.pop_back();
                    er_vars.old_date[1] = w->old_int.back();
                    w->old_int.pop_back();
                    er_vars.old_date[0] = w->old_int.back();
                    w->old_int.clear();
                    // NB natural contiguity for interned ints in DLC!
                    er_vars.new_date = data_lay_cache.get_int_value(IntInx(w->changed->ref_inx));
                    notify_server(w->changed, er_vars.old_date, er_vars.new_date);
                    er_vars.old_date = { 1970, 1, 1 };
                    er_vars.new_int = nullptr;
                    dirty_date_ref_vec.push_back(w->changed->ref_inx);
                    dirty_date_addr_vec.push_back(w->changed->addr_inx());
                    w->changed = nullptr;
                }
            }
            changed.clear();
        }
        // check bulk queries that may have stale export data
        // eg selected_row, selection_col, selected_key
        uint32_t* uint_ptr{ nullptr };
        char* str_ptr{ nullptr };
        for (auto qeit = query_export_map.begin(); qeit != query_export_map.end(); ++qeit) {
            if (bulk.is_dirty(qeit->first)) {
                er_vars.ce_handle = bulk.get_handle(qeit->first);
                er_vars.ce_dirty_set_ptr = bulk.get_dirty(er_vars.ce_handle);
                CEDataRefMap& ce_data_ref_map{ qeit->second };
                for (auto dsit = er_vars.ce_dirty_set_ptr->begin(); 
                                dsit != er_vars.ce_dirty_set_ptr->end(); ++dsit) {
                    CacheExport ce{ *dsit };
                    DataRef* data_ref{ ce_data_ref_map[ce] };
                    switch (ce) {
                    case ce_selection_col:
                    case ce_selected_row:
                        uint_ptr = bulk.get_exported_int(er_vars.ce_handle, ce);
                        data_lay_cache.update_int(data_ref->ref_inx, *uint_ptr);
                        dirty_int_ref_vec.push_back(data_ref->ref_inx);
                        dirty_int_addr_vec.push_back(data_ref->addr_inx());
                        break;
                    case ce_selected_key:
                        str_ptr = (char*)bulk.get_exported_str(er_vars.ce_handle, ce);
                        data_lay_cache.update_extern_string(data_ref->ref_inx, (const char*)str_ptr);
                        dirty_str_ref_vec.push_back(data_ref->ref_inx);
                        dirty_str_addr_vec.push_back(data_ref->addr_inx());
                        break;
                    }
                }
                bulk.clear_dirty(er_vars.ce_handle);
            }
        }

        // Check the dirty_<type>_vec vectors for changes in DataRef addressables
        // that drive NDF lambda recalcs
        if (!dirty_int_ref_vec.empty()) {
            data_lay_cache.on_dirty(dirty_int_addr_vec, /* dirty_int_ref_vec, */
                data_lay_cache.get_int_driven_widget_vecs(),
                data_lay_cache.get_int_driven_cspec_vecs());
            dirty_int_addr_vec.clear();
            dirty_int_ref_vec.clear();
        }
        if (!dirty_str_ref_vec.empty()) {
            data_lay_cache.on_dirty(dirty_str_addr_vec, /* dirty_str_ref_vec, */
                data_lay_cache.get_str_driven_widget_vecs(),
                data_lay_cache.get_str_driven_cspec_vecs());
            dirty_str_addr_vec.clear();
            dirty_str_ref_vec.clear();
        }
        if (!dirty_bool_ref_vec.empty()) {
            data_lay_cache.on_dirty(dirty_bool_addr_vec, /* dirty_bool_ref_vec, */
                data_lay_cache.get_bool_driven_widget_vecs(),
                data_lay_cache.get_bool_driven_cspec_vecs());
            dirty_bool_addr_vec.clear();
            dirty_bool_ref_vec.clear();
        }

        // This will cause pending NDAction::push_ui to get pushed
        // if any widget fired eg a menu action from render
        if (!pending_actions.empty()) {
            PendingAction pa{ pending_actions.front() };
            pending_actions.pop_front();
            action_dispatch(pa.entity_inx, pa.event_inx);
        }

        // code to clear memo stacks here if not consumed by push_ui fired above

        pix_report(RenderPushPC, static_cast<float>(font_push_count));
        pix_report(RenderPopPC, static_cast<float>(font_pop_count));
        pix_report(RenderFPS, ImGui::GetIO().Framerate);
        bad_handle_sum = 0;
        for (auto citer = bad_handle_map.cbegin(); citer != bad_handle_map.end(); ++citer) {
            bad_handle_sum += citer->second;
        }
        pix_report(RenderBadHandlePC, (float)bad_handle_sum);

        if (render_count % 120 == 0) {   // every 120 renders eg ~2 sec
            for (auto iter = bad_handle_map.begin(); iter != bad_handle_map.end(); ++iter) {
                NDLogger::cout() << method << iter->first << " BHC: " << iter->second << std::endl;
            }
#ifdef __EMSCRIPTEN__
            ImGuiContext& g = *GImGui;
            ImGuiIO& io = ImGui::GetIO();
            if (io.WantSaveIniSettings) {
                ImGui::SaveIniSettingsToMemory();
                ini_writer.write(g.SettingsIniData.c_str(), g.SettingsIniData.size());
                io.WantSaveIniSettings = false;
            }
#endif
        }
        pix_end_event();
    }

    void server_request(const std::string& key) {
        std::stringstream msgbuf;
        msgbuf << "{ \"" << Static::nd_type_cs << "\":\"" << Static::cache_request_cs << "\",\""
            << Static::cache_key_cs << "\":\"" << key << "\"}";
        ws_send(msgbuf.str());
    }

    // We used to have two notify_server methods declared like so...
    // template <typename V, typename W>
    // void notify_server(DataRef* dref, V& old_val, W& new_val)
    // template <typename V, typename W>
    // void notify_server(DataRef* dref, V& old_val, W* new_val)
    // Which means we don't know the type at "coding time" in the method
    // even though we have all type info at the call site, and at compile
    // time. We do need that info because we have to distinguish between
    // int:0 and dbl:0; we need formatting to produce dbl:0.0.
    void notify_server(DataRef* dref, JSON& old_val, JSON& new_val) {

        const static char* method = "NDContext::notify_server_json: ";

        const char* addr = data_lay_cache.get_addr_value(dref->addr_inx);
        const char* tipe = CDTToString(dref->tipe);
        std::cout << method << "type:" << tipe << ", addr:" << addr
            << ", old: " << old_val << ", new: " << new_val << std::endl;

        std::stringstream msgbuf;
        // We supply wrapping "" for data_change_cs and caddr
        // as we know they're strings. For new_val and old_val
        // we rely on operator<< which is supplied by
        // nlohmann::json. For emscripten::val we use our own
        // operator<< from json_ops.hpp
        msgbuf << "{ \"" << Static::nd_type_cs << "\":\"" << Static::data_change_cs << "\",\""
            << Static::cache_key_cs << "\":\"" << addr << "\",\""
            << Static::new_value_cs << "\":" << new_val << ",\""
            << Static::old_value_cs << "\":" << old_val << "}";
        ws_send(msgbuf.str());
    }

    void notify_server(DataRef* dref, bool& old_val, bool* new_val) {

        const static char* method = "NDContext::notify_server_bool: ";

        const char* addr = data_lay_cache.get_addr_value(dref->addr_inx);
        const char* tipe = CDTToString(dref->tipe);
        std::cout << method << "type:" << tipe << ", addr:" << addr
            << ", old: " << old_val << ", new: " << *new_val << std::endl;

        std::stringstream msgbuf;
        // JSON impls will print true or false. No wrapping quotes needed.
        msgbuf << "{ \"" << Static::nd_type_cs << "\":\"" << Static::data_change_cs << "\",\""
            << Static::cache_key_cs << "\":\"" << addr << "\",\""
            << Static::new_value_cs << "\":" << *new_val << ",\""
            << Static::old_value_cs << "\":" << old_val << "}";
        ws_send(msgbuf.str());
    }

    void notify_server(DataRef* dref, int& old_val, int* new_val) {

        const static char* method = "NDContext::notify_server_int: ";

        const char* addr = data_lay_cache.get_addr_value(dref->addr_inx);
        const char* tipe = CDTToString(dref->tipe);
        std::cout << method << "type:" << tipe << ", addr:" << addr
            << ", old: " << old_val << ", new: " << *new_val << std::endl;

        std::stringstream msgbuf;
        // JSON impls will print an int. No wrapping quotes needed.
        msgbuf << "{ \"" << Static::nd_type_cs << "\":\"" << Static::data_change_cs << "\",\""
            << Static::cache_key_cs << "\":\"" << addr << "\",\""
            << Static::new_value_cs << "\":" << *new_val << ",\""
            << Static::old_value_cs << "\":" << old_val << "}";
        ws_send(msgbuf.str());
    }

    void notify_server(DataRef* dref, double& old_val, double* new_val) {

        const static char* method = "NDContext::notify_server_dbl: ";

        const char* addr = data_lay_cache.get_addr_value(dref->addr_inx);
        const char* tipe = CDTToString(dref->tipe);
        std::cout << method << "type:" << tipe << ", addr:" << addr
            << ", old: " << old_val << ", new: " << *new_val << std::endl;

        std::stringstream msgbuf;
        // JSON impls will print a dbl, unless it's an int as well. For
        // example 1.0===1. We need to ensure the decimal place is present
        // so the value isn't interpreted as an int.
        msgbuf << "{ \"" << Static::nd_type_cs << "\":\"" << Static::data_change_cs << "\",\""
            << Static::cache_key_cs << "\":\"" << addr << "\",\""
            << Static::new_value_cs << "\":" << std::showpoint << *new_val << ",\""
            << Static::old_value_cs << "\":" << old_val << "}" << std::noshowpoint;
        ws_send(msgbuf.str());
    }

    void notify_server(DataRef* dref, const char* old_val, const char* new_val) {

        const static char* method = "NDContext::notify_server_str: ";

        const char* addr = data_lay_cache.get_addr_value(dref->addr_inx);
        const char* tipe = CDTToString(dref->tipe);
        std::cout << method << "type:" << tipe << ", addr:" << addr
            << ", old: " << old_val << ", new: " << new_val << std::endl;

        std::stringstream msgbuf;
        msgbuf << "{ \"" << Static::nd_type_cs  << "\":\"" << Static::data_change_cs << "\",\""
            << Static::cache_key_cs << "\":\""  << addr << "\",\""
            << Static::new_value_cs << "\":\""  << new_val << "\",\""
            << Static::old_value_cs << "\":\""  << old_val << "\",\""
            << Static::offset_cs    << "\":"    << dref->offset << "}";
        ws_send(msgbuf.str());
    }

    void notify_server(DataRef* dref, YMD& old_date, int* new_date) {

        const static char* method = "NDContext::notify_server_ymd: ";

        const char* addr = data_lay_cache.get_addr_value(dref->addr_inx);
        const char* tipe = CDTToString(dref->tipe);
        std::cout << method << "type:" << tipe << ", addr:" << addr
            << ", old: " << old_date << ", new: [" 
            << new_date[0] << "," << new_date[1] << "," << new_date[2]
            << "]" << std::endl;

        std::stringstream msgbuf;
        // old_date is decled YMD, so will select the ufuncs operator<<
        msgbuf << "{ \"" << Static::nd_type_cs << "\":\"" << Static::data_change_cs << "\",\""
            << Static::cache_key_cs << "\":\"" << addr << "\",\""
            << Static::new_value_cs << "\":[" << new_date[0] << "," << new_date[1] << "," << new_date[2] << "],\""
            << Static::old_value_cs << "\":" << old_date << "}" << std::noshowpoint;
        ws_send(msgbuf.str());
    }

    void dispatch_events(std::queue<JSON>& events) {
        const static char* method = "NDContext::dispatch_events: ";

        // NB we are invoked by pump_messages(), so not on the
        // render hot path, and can invoke action_dispatch() directly
        while (!events.empty()) {
            JSON resp = events.front();
            // NDLogger::cout() << method << JPrettyPrint(resp) << std::endl;
            std::string nd_type(JAsString(resp, Static::nd_type_cs));
            // polymorphic as types are hidden inside change
            // Is this a CacheResponse for layout or data?
            if (nd_type == Static::cache_response_cs) {
                if (JAsString(resp, Static::cache_key_cs) == Static::data_cs) {
                    real_data = resp[Static::value_cs];
                    data_loaded = true;
                }
                else if (JAsString(resp, Static::cache_key_cs) == Static::layout_cs) {
                    real_layout = resp[Static::value_cs];
                    layout_loaded = true;
                }
                if (cache_is_loaded()) {
                    data = real_data;
                    layout = real_layout;
                    data_lay_cache.on_json(data, layout, [&]() {on_dlc_init(); } );
                    NDLogger::cout() << method << "CACHE_LOADED" << std::endl;
                    action_dispatch(ninx_GUI, einx_CacheLoaded);
                }
            }
            // Is this a DataChange?
            else if (nd_type == Static::data_change_cs) {
                std::string ckey = JAsString(resp, Static::cache_key_cs);
                data_lay_cache.on_data_change(ckey, resp);
            }
            else if (nd_type == Static::data_change_confirmed_cs) {
                // TODO: add check that type has not mutated
            }
            else if (nd_type == Static::data_change_rejected_cs) {
                NDLogger::cerr() << method << "CHANGE_REJECT key:" << resp[Static::cache_key_cs]
                    << ", new_value: " << resp[Static::new_value_cs] << std::endl;
            }
            else if (nd_type == Static::function_result_cs) {
                // see src/web/incdec.js, especially ret_val
                int raw_fn_inx = JAsInt(resp, Static::query_id_cs);
                const char* func_name{ data_lay_cache.get_func_name(raw_fn_inx) };
                assert(func_name != nullptr);
                if (JContains(resp, Static::error_cs)) {
                    std::string errmsg{JAsString(resp, Static::error_cs)};
                    NDLogger::cerr() << method << "FUNC_FAIL: " << func_name
                        << ", error: " << errmsg << std::endl;
                }
                else {
                    std::string addr = JAsString(resp, Static::cache_key_cs);
                    NDLogger::cout() << method << "FuncName: " << func_name
                        << ", addr: " << addr << std::endl;
                    // propogate the change into DLC wasm
                    data_lay_cache.on_data_change(addr, resp);
                    // propogate change to server side
                    AddrInx ainx = data_lay_cache.get_addr_inx(addr);
                    DataRef* chngd_data_ref = data_lay_cache.get_data_ref(ainx);
                    if (JContains(resp, Static::old_value_cs) &&
                            JContains(resp, Static::new_value_cs)) {
                        JSON ov = resp[Static::old_value_cs];
                        JSON nv = resp[Static::new_value_cs];
                        notify_server(chngd_data_ref, ov, nv);
                    }
                }
            }
            // Bulk or live event not handled above;
            // often includes an action_dispatch.
            else {
                on_event(resp);
            }
            events.pop();
        }
    }

    bool db_app() { return bulk.db_app(); }
    void set_done(bool d) { bulk.set_done(d); }

    void on_ws_open() {
        data_loaded = false;
        layout_loaded = false;
        server_request(Static::data_cs);
        server_request(Static::layout_cs);
    }

    void on_event(const JSON& evnt_msg) {
        const static char* method = "NDContext::on_event: ";

        if (!JContains(evnt_msg, Static::nd_type_cs)) {
            NDLogger::cerr() << method << "no nd_type in " << evnt_msg << std::endl;
            return;
        }
        std::string nd_type = JAsString(evnt_msg, Static::nd_type_cs);
        // All bulk events have query_id
        if (JContains(evnt_msg, Static::query_id_cs)) {
            std::string qid = JAsString(evnt_msg, Static::query_id_cs);
            NDLogger::cout() << method << nd_type << ", QID: " << qid << std::endl;

            EntityInx ninx{ data_lay_cache.template get_string_index<EntityID>(qid, CST::QueryID) };
            EventInx einx_db{ data_lay_cache.template get_string_index<Event>(nd_type, CST::DBEvent) };
            EventInx einx_ss{ data_lay_cache.template get_string_index<Event>(nd_type, CST::SubSysEvent) };

            // Remember, here we're invoked by pump_messages(), not by
            // ctx.Render(), so we're not on the hot path and can dispatch
            // actions directly here.
            if (einx_db == einx_Command) {
                db_status_color = amber;
            }
            else if (einx_db == einx_Query) {
                db_status_color = amber;
            }
            else if (einx_db == einx_CommandResult) {
                db_status_color = green;
                action_dispatch(ninx, einx_db); // qid, nd_type);
            }
            else if (einx_db == einx_QueryResult) {
                db_status_color = green;
                // Typically, a QueryResult is followed by dispatch
                // of a BatchRequest. 
                action_dispatch(ninx, einx_db); // qid, nd_type);
            }
            else if (einx_db == einx_BatchResponse) {
                db_status_color = green;
                action_dispatch(ninx, einx_db); // qid, nd_type);
            }
            else if (einx_ss == einx_Online) {
                // DB is online
                // so we can just flip status button color here
                db_status_color = amber;
                // signal DuckDB online
                action_dispatch(ninx_DuckDB, einx_Online);
            }
            else {
                NDLogger::cerr() << method << JPrettyPrint(evnt_msg) << std::endl;
            }
        }
        else if (std::string_view(nd_type) == std::string_view(Static::live_response_cs)) {
            assert(JContains(evnt_msg, Static::tickers_cs));
            if (JContains(evnt_msg, Static::error_cs)) {
                NDLogger::cerr() << method << "SUB_FAIL: " << evnt_msg << std::endl;
            }
            else {
                live.on_sub(evnt_msg);
            }
        }
        else if (std::string_view(nd_type) == std::string_view(Static::live_update_cs)) {
            live.on_update(evnt_msg);
        }
    }

    void register_font(const std::string& name, ImFont* f) { font_map[name] = f; }
    void register_ws_sender(VSFunc send) { ws_send = send; }
    void register_msg_pump(VVFunc mpf) { msg_pump = mpf; }
    void pump_messages() { msg_pump(); }

protected:
    int* cspec_int(CacheSpecifier spec, IntValMap& int_val_map, int* target = nullptr) {
        return data_lay_cache.cspec_int(spec, int_val_map, target);
    }

    size_t* cspec_word(CacheSpecifier spec, WordValMap& word_val_map, size_t* target = nullptr) {
        return data_lay_cache.cspec_word(spec, word_val_map, target);
    }


    bool* cspec_bool(CacheSpecifier spec, BoolValMap& bool_val_map, bool* target = nullptr) {
        return data_lay_cache.cspec_bool(spec, bool_val_map, target);
    }

    const char* cspec_string(CacheSpecifier spec, StrValMap& str_val_map, const char* dflt) {
        return data_lay_cache.cspec_string(spec, str_val_map, dflt);
    }

    float* cspec_float(CacheSpecifier spec, FloatValMap& float_val_map, float* target = nullptr) {
        return data_lay_cache.cspec_float(spec, float_val_map, target);
    }

    double* cspec_double(CacheSpecifier spec, DoubleValMap& dbl_val_map, double* target = nullptr) {
        return data_lay_cache.cspec_double(spec, dbl_val_map, target);
    }

    DataRef* cspec_data_ref(CacheSpecifier spec, WidgetPtr w) {
        return data_lay_cache.cspec_data_ref(spec, w);
    }
    
    void dispatch_render(WidgetPtr w) {
        // const static char* method = "NDContext::dispatch_render: ";
        // w["rname"] resolve & invoke
        switch (w->rname) {
        case RenderMethod::Noop:
            render_noop(w);
            break;
        case RenderMethod::Home:
            render_home(w);
            break;
        case RenderMethod::InputInt:
            render_input_int(w);
            break;
        case RenderMethod::InputDouble:
            render_input_double(w);
            break;
        case RenderMethod::InputString:
            render_input_string(w);
            break;
        case RenderMethod::InputTextArea:
            render_input_text_area(w);
            break;
        case RenderMethod::Combo:
            render_combo(w);
            break;
        case RenderMethod::Checkbox:
            render_checkbox(w);
            break;
        case RenderMethod::Text:
            render_text(w);
            break;
        case RenderMethod::Button:
            render_button(w);
            break;
        case RenderMethod::BulkTable:
            render_bulk_table(w);
            break;
        case RenderMethod::LiveTable:
            render_live_table(w);
            break;
        case RenderMethod::Footer:
            render_footer(w);
            break;
        case RenderMethod::DebugFooter:
            render_debug_footer(w);
            break;
        case RenderMethod::DatePicker:
            render_date_picker(w);
            break;
        case RenderMethod::DuckTableSummaryModal:
            render_duck_table_summary_modal(w);
            break;
        case RenderMethod::LoadingModal:
            render_loading_modal(w);
            break;
        case RenderMethod::Separator:
            render_separator(w);
            break;
        case RenderMethod::SameLine:
            render_same_line(w);
            break;
        case RenderMethod::NewLine:
            render_new_line(w);
            break;
        case RenderMethod::Spacing:
            render_spacing(w);
            break;
        case RenderMethod::AlignTextToFramePadding:
            render_align_text_to_frame_padding(w);
            break;
        case RenderMethod::BeginChild:
            render_begin_child(w);
            break;
        case RenderMethod::EndChild:
            render_end_child(w);
            break;
        case RenderMethod::BeginGroup:
            render_begin_group(w);
            break;
        case RenderMethod::EndGroup:
            render_end_group(w);
            break;
        case RenderMethod::PushFont:
            render_push_font(w);
            break;
        case RenderMethod::PopFont:
            render_pop_font(w);
            break;
        case RenderMethod::Window:
            render_window(w);
            break;
        case RenderMethod::ShadedPlot:
            render_shaded_plot(w);
            break;
        case RenderMethod::MemoryEditor:
            render_memory_editor(w);
            break;
        case RenderMethod::LivePricesPlot:
            render_live_prices_plot(w);
            break;
        case RenderMethod::Curve:
            render_curve(w);
            break;
        case RenderMethod::PlotHover:
            render_plot_hover(w);
            break;
        default:
            // TODO: error
            break;
        }
    }

    void dispatch_pre_render(WidgetPtr w) {
        switch (w->rname) {
        case RenderMethod::MemoryEditor:
            pre_render_memory_editor(w);
            break;
        default:
            break;
        }
    }


    void compound_string(char* buf, int buflen, const char* s1,
                            const char* s2, const char* sep = nullptr) {
        // First, compose the compound action sequence key from action_id and nd_event
        // NB action_id will be a widget_id or query_id
        char* dest = buf;
        size_t space = buflen;
        size_t slen = strlen(s1);
        memset(dest, 0, space);
        strncpy(dest, s1, space);
        dest += slen;
        space -= slen;
        if (sep != nullptr) {
            slen = strlen(sep);
            strncpy(dest, sep, space);
            dest += slen;
            space -= slen;
        }
        strncpy(dest, s2, space);
    }

    void action_dispatch(EntityInx ninx, EventInx einx) {
        const static char* method = "NDContext::action_dispatch: ";

        NDLogger::cout() << method << "EntityInx(" << ninx
            << "), EventInx(" << einx << ")" << std::endl;

        // hotwire the data_lay_cache logging here
        // NB app supplied actions for { ninx_FooterDLCButton, einx_Click }
        // will still work...
        if (ninx == ninx_FooterDLCButton && einx == einx_Click) {
            data_lay_cache.report_cache_state();
        }

        std::list<InFlight> new_in_flight_list;
        ActionKey akey{ ninx, einx };
        ActionVec* avec = data_lay_cache.get_action_vec(akey);
        if (avec) {
            InFlight resume;
            // we have a match in data.actions to kick off a sequence
            action_execute(avec, 0, resume);
            // If there's a continuation, add to new list
            if (resume.next.is_valid())
                new_in_flight_list.push_back(resume);
        }
        // If there's an action specified in data.actions, we've executed it,
        // and captured the resumption in InFlight resume. So now we check if
        // there were any in flight sequences waiting for an action.event
        auto if_iter = in_flight_list.begin();
        while (if_iter != in_flight_list.end()) {
            if (if_iter->entity_id == ninx && einx == if_iter->next) {
                // we have an in flight match with action.event so execute
                // then add any resumption to new list
                InFlight resume;
                action_execute(if_iter->sequence, if_iter->inx, resume);
                if (resume.next.is_valid())
                    new_in_flight_list.push_back(resume);
            }
            else {
                // this in flight didn't match, so just copy to new list
                new_in_flight_list.push_back(*if_iter);
            }
            if_iter++;
        }
        // Do we have any continuations in hand?
        // If so swap the in flight lists
        if (!new_in_flight_list.empty()) {
            in_flight_list.swap(new_in_flight_list);
        }
        if (!new_in_flight_list.empty()) {
            NDLogger::cerr() << method << "new_in_flight_list.size:" << new_in_flight_list.size() << std::endl;
        }
    }


    void action_execute(ActionVec* action_seq, int action_inx, InFlight& resume) {
        const static char* method = "NDContext::action_execute: ";

        assert(action_seq != nullptr);
        size_t seq_len = action_seq->size(); // JSize(action_seq);
        if (action_inx >= seq_len) {
            NDLogger::cerr() << method << "ACT_EXEC: inx(" << action_inx
                << ") >= len(" << seq_len << ")" << std::endl;
            return;
        }
        const NDAction& action_defn{ (*action_seq)[action_inx] };
        // Now we have a matched action definition in hand we can look
        // for UI push/pop and DB scan/query. If there's both push and pop,
        // pop goes first naturally!
        if (render_is_valid(action_defn.pop_ui)) {
            // for pops we supply the rname, not the pushable name so
            // the context can check the widget type on pops
            pending_pops.push_back(action_defn.pop_ui);
        }
        if (action_defn.push_ui.is_valid()) {
            // for pushes we supply widget_id, not the rname
            pending_pushes.push_back(action_defn.push_ui);
        }
        // Finally, do we have a DB or function op to handle?
        if (event_is_valid(action_defn.action)) {
            if (action_defn.action == EventType::etFunctionSync
                    || action_defn.action == EventType::etFunctionAsync) {
                func_dispatch(action_defn);
            }
            else if (action_defn.action == EventType::etLiveRequest) {
                live_dispatch(action_defn);
            }
            else {
                db_dispatch(action_defn);
            }
            // We've dispatched a DB op from a sequence, so there's a 
            // continuation if this is not the last action.
            if (++action_inx < seq_len) {
                resume.sequence = action_seq;
                resume.inx = action_inx;
                resume.entity_id = action_defn.entity_id;
                resume.next = event_type_to_event_inx(next_event(action_defn.action));
            }
        }
    }

    void func_dispatch(const NDAction& action_defn) {
        int raw_func_inx = data_lay_cache.get_func_inx(action_defn.entity_id);
        auto func_request = JNewObject();
        JSet(func_request, Static::nd_type_cs, EventTypeToString(action_defn.action));
        JSet(func_request, Static::query_id_cs, raw_func_inx);
        JSet(func_request, Static::data_cs, data);
        // async slow path for funcs that await
        if (action_defn.action == etFunctionAsync) {
            // ems: will invoke ems_db_dispatch to window.postMessage(func_request)
            // win32: posts into db_loop
            bulk.db_dispatch(func_request);
        }
        else {  // sync fast path
#ifdef __EMSCRIPTEN__
            // no ret val as exec_js_action_sync invokes on_db_result,
            // so result obj will get picked up by dispatch_events
            exec_js_action_sync(raw_func_inx, data.as_handle(),
                                            return_value.as_handle());
#else
            bulk.db_dispatch(func_request);
#endif
        }
    }

    void db_dispatch(const NDAction& action_defn) {
        // const static char* method = "NDContext::db_dispatch: ";

        auto db_request = JNewObject();
        JSet(db_request, Static::nd_type_cs, EventTypeToString(action_defn.action));
        const char* qid = data_lay_cache.get_string_value(action_defn.entity_id);
        assert(qid != nullptr);
        JSet(db_request, Static::query_id_cs, qid);
        // BatchRequest just needs QID, no SQL; Command and Query need SQL
        if (action_defn.action != etBatchRequest) {
            assert(action_defn.cname.is_valid());
            const char* cname_sql = data_lay_cache.get_addr_value(action_defn.cname);
            assert(cname_sql != nullptr);
            DataRef* data_ref = data_lay_cache.get_data_ref(action_defn.cname);
            assert(data_ref != nullptr);
            const char* sql = data_lay_cache.template get_string_value<AddrInx>(data_ref->ref_inx);
            assert(sql != nullptr);
            JSet(db_request, Static::sql_cs, sql);
        }
        bulk.db_dispatch(db_request);
    }

    void live_dispatch(const NDAction& action_defn) {
        // const static char* method = "NDContext::live_dispatch: ";

        auto lv_request = JNewObject();
        JSet(lv_request, Static::nd_type_cs, EventTypeToString(action_defn.action));
        assert(action_defn.cname.is_valid());
        const char* cname_tickers = data_lay_cache.get_addr_value(action_defn.cname);
        assert(cname_tickers != nullptr);
        DataRef* ticker_list_data_ref = data_lay_cache.get_data_ref(action_defn.cname);
        assert(ticker_list_data_ref != nullptr);
        assert(ticker_list_data_ref->tipe == cdStrVec);

        StrInx sinx{ ticker_list_data_ref->ref_inx };
        uint32_t ticker_count = 0;
        ld_ticker_list.clear();
        for (; ticker_count < ticker_list_data_ref->size; ticker_count++) {
            ld_ticker_list.push_back(data_lay_cache.get_string_value(sinx));
            sinx++;
        }
        JSet(lv_request, Static::tickers_cs, JArray(ld_ticker_list));
        std::stringstream reqbuf;
        reqbuf << lv_request;
        ws_send(reqbuf.str());
    }

    // Render functions
    void render_noop(WidgetPtr) { }

    void render_menu_bar(WidgetPtr w) {
        // Each value in the menubar StrVec is a top level data key
        // to a menu defn
        DataRef* menu_bar_data_ref = cspec_data_ref(cs_menu_bar, w);
        if (menu_bar_data_ref != nullptr && ImGui::BeginMenuBar()) {
            StrInx mbar_inx{ menu_bar_data_ref->ref_inx };
            for (uint32_t i = 0; i < menu_bar_data_ref->size; i++) {
                const char* menu_name = data_lay_cache.get_string_value(mbar_inx);
                if (menu_name != nullptr && ImGui::BeginMenu(menu_name)) {
                    AddrInx menu_addr_inx = data_lay_cache.get_menu_address_inx(menu_name);
                    DataRef* menu_data_ref = data_lay_cache.get_menu_data_ref(menu_addr_inx);
                    if (menu_data_ref != nullptr) {
                        StrInx mitem_inx{ menu_data_ref->ref_inx };
                        for (uint32_t j = 0; j < menu_data_ref->size; j++) {
                            // TODO: add enabled/disabled logic
                            const char* menu_item = data_lay_cache.get_string_value(mitem_inx);
                            assert(menu_item != nullptr);
                            if (ImGui::MenuItem(menu_item)) {
                                pending_actions.push_back({ mitem_inx(), einx_Menu});
                            }
                            mitem_inx++;
                        }
                    }
                    ImGui::EndMenu();
                }
                mbar_inx++;
            }
            ImGui::EndMenuBar();
        }
    }

    // NB render_menu_pop_item is never on the render stack, and is not
    // invoked by dispatch_render. Instead it's possibly invoked directly
    // from render_table if the table has a menupop.
    // 
    // useful popup level discussion
    // https://github.com/ocornut/imgui/discussions/3773
    bool render_menu_pop_item(WidgetPtr parent, DataRef* menupop_data_ref) {
        const static char* method = "NDContext::render_menu_pop_item: ";

        menu_pop_vars.ret_val = false;
        // cspec::menupop is a Str and a menu_name in data.menus.
        // NB BeginPopupContextItem() attaches to the previously
        // rendered widget, unless it's a table, in which case 
        // we invoke TableBeginContextMenuPopup

        // any render method rendering an imgui window
        // should call render_menu_pop_window() (NYI)
        assert(parent->rname != RenderMethod::Window);

        // Currently only render_bulk_table() invokes us. In future 
        // we'll loosen this assert to accept menupop_data_refs
        // from other (non Window) render methods. Since
        // render_duck_table_summary_modal() is modal it changes
        // event flow; we'd have to make the parent window of
        // the summary table non modal for rclicks to get
        // dispatched here. 
        assert(bulk_tbl_vars.menupop_data_ref || live_tbl_vars.menupop_data_ref);

        switch (parent->rname) {
        case LiveTable:
        case BulkTable: // prep TableMemEditContext for subsequent render_memory_editor()
            // prep for render_memory_editor() bulk.init_range() invocation

            if ((ImGui::GetCurrentTable() != nullptr)
                // IsContextPopupOpen is set true by TableOpenContextMenu()
                // which is called by EndTable, TableHeader and TableHeadersRow.
                // So TableOpenContextMenu() opens the menu, and we attach
                // items here.
                && ImGui::GetCurrentTable()->IsContextPopupOpen
                // only interested in col specific, not boundary clicks 
                && (ImGui::GetCurrentTable()->ContextPopupColumn != -1)) {

                menu_pop_vars.col = ImGui::GetCurrentTable()->ContextPopupColumn;

                if (ImGui::TableBeginContextMenuPopup(ImGui::GetCurrentTable())) {
                    StrInx mpop_inx{ menupop_data_ref->ref_inx };
                    for (uint32_t i = 0; i < menupop_data_ref->size; i++) {
                        const char* menu_pop_item = data_lay_cache.get_string_value(mpop_inx);
                        if (menu_pop_item != nullptr && ImGui::MenuItem(menu_pop_item)) {
                            pending_actions.push_back({ mpop_inx(), einx_Menu });
                            // start new memo with col index
                            mem_edit_memo.clear();
                            mem_edit_memo.int_map[cs_cindex] = menu_pop_vars.col;
                            menu_pop_vars.ret_val = true;
                        }
                        mpop_inx++;
                    }
                    ImGui::EndPopup();
                }
            }
        default:
            // TODO: non table non window popup impls should go here
            // and use ImGui::BeginPopupContextItem()
            break;
        }
        return menu_pop_vars.ret_val;
    }

    void render_home(WidgetPtr w) {
        const static char* method = "NDContext::render_home: ";
        static int default_home_flags = ImGuiWindowFlags_None; 

        const char* title = cspec_string(cs_title, w->cspec_str, method);
        LocalFont title_font(w, cs_title_font, cs_title_font_size);
        int window_flags = default_home_flags;
        cspec_int(cs_window_flags, w->cspec_int, &window_flags);

        ImGui::Begin(title, nullptr, window_flags);

        if (cache_is_loaded()) {
            render_menu_bar(w);
            for (int inx = 0; inx < w->children.size(); inx++) {
                dispatch_render(w->children[inx]);
            }
        }
        else {
            // we're using init_layout/data, so render last crit error
            if (show_stopper != Clear) {
                switch (show_stopper) {
                case Clear:
                case EndCritical:
                    // TODO
                    break;
                case WebSockConnectionFailed:
                    if (critical_messages[WebSockConnectionFailed].empty()) {
                        compound_string(string_buffer, STR_BUF_LEN,
                            Static::could_not_connect_cs, server_url.c_str(), Static::space_cs);
                        critical_messages[WebSockConnectionFailed] = std::string(string_buffer);
                    }
                    for (int i = WebSockConnectionFailed; i < EndCritical; ++i) {
                        ImGui::TextUnformatted(critical_messages[WebSockConnectionFailed].c_str());
                    }
                }
            }
        }
        ImGui::End();
    }

    void render_input_int(WidgetPtr w) {
        // const static char* method = "NDContext::render_input_int: ";

        int step = 1;
        cspec_int(cs_step, w->cspec_int, &step);
        int step_fast = 1;
        cspec_int(cs_step_fast, w->cspec_int, &step);
        int flags = 0;
        cspec_int(cs_flags, w->cspec_int, &flags);

        DataRef* int_data_ref = cspec_data_ref(cs_cname, w);
        assert(int_data_ref != nullptr);
        assert(int_data_ref->tipe == cdInt);
        IntInx iinx{ int_data_ref->ref_inx };
        int* int_ptr = data_lay_cache.get_int_value(iinx);
        assert(int_ptr != nullptr);
        int old_val = *int_ptr;

        // get hold of the cname addr to use as default label value
        AddrInx addr{int_data_ref->addr_inx};
        const char* cname = data_lay_cache.get_addr_value(addr);
        const char* label = cspec_string(cs_label, w->cspec_str, cname);

        ImGui::InputInt(label, int_ptr, step, step_fast, flags);
        // int editting doesn't produce so much jitter as str
        if (*int_ptr != old_val) {
            w->old_int.push_back(old_val);
            w->changed = int_data_ref;
            changed.push_back(w);
        }
    }

    void render_input_double(WidgetPtr w) {
        // const static char* method = "NDContext::render_input_double: ";

        double step = 1.0;
        cspec_double(cs_step, w->cspec_double, &step);
        double step_fast = 1.0;
        cspec_double(cs_step_fast, w->cspec_double, &step_fast);
        int flags = 0;
        cspec_int(cs_flags, w->cspec_int, &flags);
        const char* fmt = cspec_string(cs_format, w->cspec_str, Static::default_input_double_format_cs);

        DataRef* dbl_data_ref = cspec_data_ref(cs_cname, w);
        assert(dbl_data_ref != nullptr);
        assert(dbl_data_ref->tipe == cdDouble);
        DoubleInx dinx{ dbl_data_ref->ref_inx };
        double* dbl_ptr = data_lay_cache.get_double_value(dinx);
        assert(dbl_ptr != nullptr);
        double old_val = *dbl_ptr;

        // get hold of the cname addr to use as default label value
        AddrInx addr{ dbl_data_ref->addr_inx };
        const char* cname = data_lay_cache.get_addr_value(addr);
        const char* label = cspec_string(cs_label, w->cspec_str, cname);
        ImGui::InputDouble(label, dbl_ptr, step, step_fast, fmt, flags);
        // TODO: refactor to pending action
        // copy local copy back into cache
        if (*dbl_ptr != old_val) {
            w->old_double.push_back(old_val);
            w->changed = dbl_data_ref;
            changed.push_back(w);
        }
    }

    void render_input_string(WidgetPtr w) {
        // const static char* method = "NDContext::render_input_string: ";
        static int text_flags{ ImGuiInputTextFlags_None };

        text_flags = ImGuiInputTextFlags_None;
        cspec_int(cs_flags, w->cspec_int, &text_flags);

        DataRef* str_data_ref = cspec_data_ref(cs_cname, w);
        assert(str_data_ref != nullptr);
        assert(str_data_ref->tipe == cdStr);
        StrInx sinx{ str_data_ref->ref_inx };
        const char* cptr = data_lay_cache.get_string_value(sinx);
        assert(cptr != nullptr);
        assert(w->buffer != nullptr);

        // if widget buffer not init, cp the cached str in
        if (w->buffer_not_set())
            w->set_buffer(cptr);

        // get hold of the cname addr to use as default label value
        AddrInx addr{ str_data_ref->addr_inx };
        const char* cname = data_lay_cache.get_addr_value(addr);
        const char* label = cspec_string(cs_label, w->cspec_str, cname);

        // returns true on every change, not just when edit done
        ImGui::InputText(label, w->buffer, w->buffer_size, text_flags);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            if (std::string_view(cptr) != std::string_view(w->buffer)) {
                // in render_input_int() and render_input_double()
                // DLC gives the render meth a ptr to the DLC's copy.
                // Obv strings are not the same, and we have to complete
                // the copying from widget buffer to DLC at the end of
                // the edit, so that the next visit here won't copy the
                // old value over the edit result because clear_buffer()
                // results in buffer_not_set() being true, and then
                // pre edit copy overwrites the old val.
                data_lay_cache.update_string(str_data_ref->ref_inx, w->buffer);
                w->changed = str_data_ref;
                changed.push_back(w);
                // post_render will call clear_buffer() after notify_server()
            }
        }
    }

    void render_input_text_area(WidgetPtr w) {
        // const static char* method = "NDContext::render_input_text_area: ";

        txt_area_vars.text_flags = ImGuiInputTextFlags_None;
        txt_area_vars.line_height = 4;
        cspec_int(cs_flags, w->cspec_int, &txt_area_vars.text_flags);
        cspec_int(cs_line_height, w->cspec_int, &txt_area_vars.line_height);

        DataRef* str_data_ref = cspec_data_ref(cs_cname, w);
        assert(str_data_ref != nullptr);
        assert(str_data_ref->tipe == cdStr);
        StrInx sinx{ str_data_ref->ref_inx };
        const char* cptr = data_lay_cache.get_string_value(sinx);
        assert(cptr != nullptr);
        assert(w->buffer != nullptr);

        // if widget buffer not init, cp the cached str in
        if (w->buffer_not_set())
            w->set_buffer(cptr);

        // get hold of the cname addr to use as default label value
        AddrInx addr{ str_data_ref->addr_inx };
        const char* cname = data_lay_cache.get_addr_value(addr);
        const char* label = cspec_string(cs_label, w->cspec_str, cname);

        // returns true on every change, not just when edit done
        txt_area_vars.size[1] = ImGui::GetTextLineHeight() * txt_area_vars.line_height;
        ImGui::InputTextMultiline(label, w->buffer, w->buffer_size,
            txt_area_vars.size, txt_area_vars.text_flags);

        if (ImGui::IsItemDeactivatedAfterEdit()) {
            if (std::string_view(cptr) != std::string_view(w->buffer)) {
                // in render_input_int() and render_input_double()
                // DLC gives the render meth a ptr to the DLC's copy.
                // Obv strings are not the same, and we have to complete
                // the copying from widget buffer to DLC at the end of
                // the edit, so that the next visit here won't copy the
                // old value over the edit result because clear_buffer()
                // results in buffer_not_set() being true, and then
                // pre edit copy overwrites the old val.
                data_lay_cache.update_string(str_data_ref->ref_inx, w->buffer);
                w->changed = str_data_ref;
                changed.push_back(w);
                // post_render will call clear_buffer()
            }
        }
    }

    void render_combo(WidgetPtr w) {
        const static char* method = "NDContext::render_combo: ";

        combo_vars.step = 1;
        const char* label = cspec_string(cs_label, w->cspec_str, method);
        cspec_int(cs_step, w->cspec_int, &combo_vars.step);

        DataRef* combo_list_data_ref = cspec_data_ref(cs_cname, w);
        DataRef* combo_inx_data_ref = cspec_data_ref(cs_cindex, w);
        assert(combo_list_data_ref != nullptr);
        assert(combo_inx_data_ref != nullptr);
        if (w->buffer_not_set()) {
            assert(combo_list_data_ref->tipe == cdStrVec);
            assert(combo_list_data_ref->size < ND_MAX_COMBO_LIST);
            StrInx sinx{ combo_list_data_ref->ref_inx };
            for (combo_vars.count = 0; combo_vars.count < combo_list_data_ref->size; combo_vars.count++) {
                w->append_buffer(data_lay_cache.get_string_value(sinx));
                sinx++;
            }
        }
        IntInx iinx{ combo_inx_data_ref->ref_inx };
        combo_vars.index = data_lay_cache.get_int_value(iinx);
        assert(combo_vars.index != nullptr);
        combo_vars.old_val = *combo_vars.index;
        ImGui::Combo(label, combo_vars.index, (const char**)w->buffer, combo_vars.count, combo_vars.count);
        combo_vars.new_val = *combo_vars.index;
        if (combo_vars.old_val != combo_vars.new_val) {
            w->old_int.push_back(combo_vars.old_val);
            w->changed = combo_inx_data_ref;
            changed.push_back(w);
        }
    }

    void render_checkbox(WidgetPtr w) {
        const static char* method = "NDContext::render_checkbox: ";

        DataRef* text_data_ref = cspec_data_ref(cs_text, w);
        assert(text_data_ref != nullptr);
        const char* check_text = data_lay_cache.get_string_value(StrInx(text_data_ref->ref_inx));

        // const char* check_text = cspec_string(cs_text, w->cspec_str, method);
        DataRef* bool_data_ref = cspec_data_ref(cs_cname, w);
        assert(bool_data_ref != nullptr);

        if (bool_data_ref != nullptr && bool_data_ref->tipe == cdBool) {
            BoolInx binx{ bool_data_ref->ref_inx };
            bool* bool_ptr = data_lay_cache.get_bool_value(binx);
            if (bool_ptr != nullptr) {
                bool old_val = *bool_ptr;
                ImGui::Checkbox(check_text, bool_ptr);
                if (old_val != *bool_ptr) {
                    w->old_bool.push_back(old_val);
                    w->changed = bool_data_ref;
                    changed.push_back(w);
                }
            }
        }
    }

    void render_footer(WidgetPtr w) {
        // static const char* method = "NDContext::render_footer: ";

        // TODO: understand ems mem anlytics and restore in footer
        cspec_bool(cs_show_footer_db, w->cspec_bool, &footer_show_db);
        cspec_bool(cs_show_footer_fps, w->cspec_bool, &footer_show_fps);
        cspec_bool(cs_show_footer_demo, w->cspec_bool, &footer_show_demo);
        cspec_bool(cs_show_footer_font_scale, w->cspec_bool, &footer_show_font_scale);
        cspec_bool(cs_show_footer_style, w->cspec_bool, &footer_show_style);

        ImGui::BeginGroup();
        if (footer_show_db) {
            // Push colour styling for the DB button
            ImGui::PushStyleColor(ImGuiCol_Button, (ImU32)db_status_color);
            if (ImGui::Button("DB")) {
                pending_actions.push_back({ ninx_FooterDBButton, einx_Click });
            }
            ImGui::PopStyleColor(1);
        }
        if (footer_show_fps) {
            ImGui::SameLine();
            ImGui::Text("%.3f ms/frame (%.1f FPS)", 1000.0f / ImGui::GetIO().Framerate, ImGui::GetIO().Framerate);
        }
        if (footer_show_demo) {
            ImGui::SameLine();
            ImGui::Checkbox("Demo", &show_demo);
            if (show_demo) {
                ImGui::ShowDemoWindow();
                ImPlot::ShowDemoWindow();
            }
        }
        if (footer_show_font_scale) {
            ImGuiStyle& style = ImGui::GetStyle();
            ImGui::SameLine();
            ImGui::Text("FontScale");
            ImGui::SameLine();
            if (ImGui::ArrowButton("##left", ImGuiDir_Left)) { style.FontScaleMain -= 0.25; }
            ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
            if (ImGui::ArrowButton("##right", ImGuiDir_Right)) { style.FontScaleMain += 0.25; }
            ImGui::SameLine();
            ImGui::Text("%.2f", style.FontScaleMain);
        }
        if (footer_show_style) {
            static const char* cs_combo_list[3] = { Static::dark_cs, Static::light_cs, Static::classic_cs };
            int old_val = style_coloring;
            ImGui::Combo(Static::lb_footer_style_cs, &style_coloring, cs_combo_list, 3, 3);
            if (style_coloring != old_val)
                SetStyleColoring(style_coloring);
        }
        ImGui::EndGroup();
    }

    void render_debug_footer(WidgetPtr w) {
        // static const char* method = "NDContext::render_debug_footer: ";

        // TODO: understand ems mem anlytics and restore in footer
        cspec_bool(cs_show_footer_id_stack, w->cspec_bool, &footer_show_id_stack);
        cspec_bool(cs_show_footer_font_scale, w->cspec_bool, &footer_show_font_scale);
        cspec_bool(cs_show_footer_style, w->cspec_bool, &footer_show_style);
        cspec_bool(cs_show_footer_dlc, w->cspec_bool, &footer_show_dlc);

        ImGui::BeginGroup();

        ImGui::SameLine();
        if (ImGui::Button("DLC")) {
            pending_actions.push_back({ ninx_FooterDLCButton, einx_Click });
        }

        ImGui::SameLine();
        ImGui::Checkbox("IDStack", &show_id_stack);
        if (show_id_stack) {
            ImGui::ShowStackToolWindow();
        }

        ImGui::SameLine();
        ImGui::Checkbox("Metrics", &show_metrics);
        if (show_metrics) {
            ImGui::ShowMetricsWindow();
        }

        ImGui::EndGroup();
    }

    // layout "jiggler": see imgui.h "Other layout functions"
    void render_separator(WidgetPtr) {
        ImGui::Separator();
    }

    void render_same_line(WidgetPtr) {
        ImGui::SameLine();
    }

    void render_new_line(WidgetPtr) {
        ImGui::NewLine();
    }

    void render_spacing(WidgetPtr) {
        ImGui::Spacing();
    }

    void render_align_text_to_frame_padding(WidgetPtr) {
        ImGui::AlignTextToFramePadding();
    }

    void render_date_picker(WidgetPtr w) {
        // const static char* method = "NDContext::render_date_picker: ";

        // don't bother rendering if not visible
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        if (window == nullptr || window->SkipItems)
            return;

        dp_vars.combo_flags = ImGuiComboFlags_HeightRegular;
        cspec_int(cs_combo_flags, w->cspec_int, &dp_vars.combo_flags);

        // now get hold of the YMD int[3]
        DataRef* ymd_data_ref = cspec_data_ref(cs_cname, w);
        assert(ymd_data_ref != nullptr);
        assert(ymd_data_ref->tipe == cdIntVec);
        IntInx iinx{ ymd_data_ref->ref_inx };
        int* int_ptr = data_lay_cache.get_int_value(iinx);
        assert(int_ptr != nullptr);

        // get hold of the the original cname char* in case we
        // don't have label in the cspec
        const char* cname = data_lay_cache.get_addr_value(ymd_data_ref->addr_inx);
        const char* _label = cspec_string(cs_label, w->cspec_str, cname);
        const char* label = _label == nullptr ? cname : _label;
        // label will be eg "Start date" next to the combo
        // so we need a hidden label for the Combo
        compound_string(string_buffer, STR_BUF_LEN, Static::double_hash_cs, label);

        // convert YMD int[3] to string for combo...
        std::copy_n(int_ptr, dp_vars.old_date.size(), dp_vars.old_date.begin());
        fmt_result = fmt::format_to_n(date_buffer, STR_BUF_LEN, 
            "{:04d}-{:02d}-{:02d}", dp_vars.old_date[0], 
                dp_vars.old_date[1], dp_vars.old_date[2]);
        date_buffer[fmt_result.size] = 0;
        dp_vars.new_date = dp_vars.old_date;

        // Main drop down combo for the date
        if (ImGui::BeginCombo(string_buffer, date_buffer, dp_vars.combo_flags)) {
            {   // local scope so year_month_font is popped before the day date table
                LocalFont year_month_font(w, cs_year_month_font, cs_year_month_font_size);
                // compose hidden label for the month combo box
                compound_string(string_buffer, STR_BUF_LEN, Static::month_combo_cs, label);
                dp_vars.month_index = int_ptr[Month] - 1;
                if (ImGui::Combo(string_buffer, &dp_vars.month_index, Static::months_array_cs.data(), 12)) {
                    dp_vars.new_date[Month] = 1 + dp_vars.month_index;         // jan index 0, month 1
                    int_ptr[Month] = 1 + dp_vars.month_index;
                }
                // compose hidden label for the year input int
                compound_string(string_buffer, STR_BUF_LEN, Static::year_input_int_cs, label);
                if (ImGui::InputInt(string_buffer, &int_ptr[Year])) {
                    dp_vars.new_date[Year] = int_ptr[Year];
                }
            }

            dp_vars.content_width = ImGui::GetContentRegionAvail().x;
            dp_vars.arrow_size = ImGui::GetFrameHeight();
            dp_vars.arrow_button_width = dp_vars.arrow_size * 2.0f + ImGui::GetStyle().ItemSpacing.x;
            dp_vars.bullet_size = dp_vars.arrow_size - 5.0f;
            dp_vars.bullet_button_width = dp_vars.bullet_size + ImGui::GetStyle().ItemSpacing.x;
            dp_vars.combined_width = dp_vars.arrow_button_width + dp_vars.bullet_button_width;
            dp_vars.offset = (dp_vars.content_width - dp_vars.combined_width) * 0.5f;

            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + dp_vars.offset);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 20.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, vec4z);
            ImGui::PushStyleColor(ImGuiCol_Border, vec4z);
            
            // Left arrow for previous month; compose hidden label
            compound_string(string_buffer, STR_BUF_LEN, Static::prev_month_cs, label);
            vec2[1] = vec2[0] = dp_vars.arrow_size;
            if (ImGui::ArrowButtonEx(string_buffer, ImGuiDir_Left, vec2)) {
                DecrementMonth(dp_vars.new_date);
            }
            ImGui::PopStyleColor(2);
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);

            // Centre button
            compound_string(string_buffer, STR_BUF_LEN, Static::mid_button_cs, label);
            vec2[1] = vec2[0] = dp_vars.arrow_size;
            if (ImGui::ButtonEx(string_buffer, vec2)) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, vec4z);
            ImGui::PushStyleColor(ImGuiCol_Border, vec4z);

            // Right arrow for next month
            compound_string(string_buffer, STR_BUF_LEN, Static::next_month_cs, label);
            vec2[1] = vec2[0] = dp_vars.arrow_size;
            if (ImGui::ArrowButtonEx(string_buffer, ImGuiDir_Right, vec2)) {
                IncrementMonth(dp_vars.new_date);
            }
            ImGui::PopStyleColor(2);
            ImGui::PopStyleVar();

            // Now for the day date table; a table full of DD
            // with 7 cols for Mo, Tu, We, Th, Fr, Sa, Su and 
            // several rows for the dates
            // eg  1  2  3  4  5  6  7
            //     8  9 10 11 12 13 14
            //    15 16 17 18 19 20 21
            int table_flags = ImGuiTableFlags_BordersOuter | ImGuiTableFlags_SizingFixedSame;
            cspec_int(cs_table_flags, w->cspec_int, &table_flags);
            compound_string(string_buffer, STR_BUF_LEN, Static::date_table_cs, label);
            if (ImGui::BeginTable(string_buffer, 7, table_flags)) {
                LocalFont day_date_font(w, cs_day_date_font, cs_day_date_font_size);
                for (const auto& day : Static::day_array_cs) {
                    ImGui::TableSetupColumn(day);
                }
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetStyleColorVec4(ImGuiCol_TableHeaderBg));
                ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_TableHeaderBg));
                ImGui::TableHeadersRow();
                ImGui::PopStyleColor(2);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);

                int first_day_of_month = WeekDay(1, int_ptr[Month], int_ptr[Year]);
                int month_day_count = MonthDayCount(int_ptr[Month], int_ptr[Year]);
                int month_week_count = MonthWeekCount(int_ptr[Month], int_ptr[Year]);

                for (int i = 1; i <= month_week_count; ++i) {
                    WeekDates(i, first_day_of_month, month_day_count, dp_vars.day_array);
                    for (auto day : dp_vars.day_array) {
                        if (day != 0) {
                            const bool selected = day == int_ptr[Day];
                            if (!selected) {
                                ImGui::PushStyleColor(ImGuiCol_Button, vec4z);
                                ImGui::PushStyleColor(ImGuiCol_Border, vec4z);
                            }
                            if (ImGui::Button(Static::integers_cs[day], vec2z)) {
                                // NB ImGui::Button doesn't operate directly
                                // on int_ptr data, unlike Combo and InputInt,
                                // so we set explicitly here.
                                int_ptr[Day] = day;
                                dp_vars.new_date[Day] = day;
                                ImGui::CloseCurrentPopup();
                            }
                            if (!selected)
                                ImGui::PopStyleColor(2);
                        }
                        if (day != month_day_count)
                            ImGui::TableNextColumn();
                    }
                }
                ImGui::EndTable();
            }
            ImGui::EndCombo();
        }
        if (dp_vars.new_date != dp_vars.old_date) {
            w->old_int.push_back(dp_vars.old_date[0]);
            w->old_int.push_back(dp_vars.old_date[1]);
            w->old_int.push_back(dp_vars.old_date[2]);
            w->changed = ymd_data_ref;
            changed.push_back(w);
        }
    }


    void render_text(WidgetPtr w) {
        const static char* method = "NDContext::render_text: ";

        DataRef* text_data_ref = cspec_data_ref(cs_text, w);
        const char* rtext = data_lay_cache.get_string_value(StrInx(text_data_ref->ref_inx));

        ImGui::TextUnformatted(rtext);
    }

    void render_button(WidgetPtr w) {
        const static char* method = "NDContext::render_button: ";

        DataRef* text_data_ref = cspec_data_ref(cs_text, w);
        const char* button_text = data_lay_cache.get_string_value(StrInx(text_data_ref->ref_inx));

        const char* tooltip = cspec_string(cs_tooltip, w->cspec_str, nullptr);

        DataRef* disabled_data_ref = cspec_data_ref(cs_disabled, w);
        bool* bool_ptr{ nullptr };
        if (disabled_data_ref != nullptr) {
            bool_ptr = data_lay_cache.get_bool_value(BoolInx(disabled_data_ref->ref_inx));
            ImGui::BeginDisabled(*bool_ptr);
        }

        bool clicked = ImGui::Button(button_text);
        if (tooltip != nullptr) {
            ImGui::SetItemTooltip("%s", tooltip);
        }
        if (clicked) {
            pending_actions.push_back({ w->widget_inx, einx_Click });
        }
        if (bool_ptr != nullptr) {
            ImGui::EndDisabled();
        }
    }

    
    void render_duck_table_summary_modal(WidgetPtr w) {
        const static char* method = "NDContext::render_duck_table_summary_modal: ";

        // Window, table, col layout disussion...
        // https://github.com/ocornut/imgui/issues/5478
        // ...uses these: ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter
        // removed from prev impl: ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY;
        static int default_summary_table_flags = ImGuiTableFlags_BordersOuter | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit;
        static int default_window_flags = ImGuiWindowFlags_AlwaysAutoResize;

        const char* title = cspec_string(cs_title, w->cspec_str, method);
        int table_flags = default_summary_table_flags;
        int window_flags = default_window_flags;
        cspec_int(cs_table_flags, w->cspec_int, &table_flags);
        cspec_int(cs_window_flags, w->cspec_int, &window_flags);

        DataRef* result_set_data_ref = cspec_data_ref(cs_query_id, w);
        assert(result_set_data_ref != nullptr);
        const char* query_id = data_lay_cache.get_string_value(result_set_data_ref->addr_inx);

        // menupop is an optional cspec, so possibly nullptr here
        smry_tbl_vars.menupop_data_ref = cspec_data_ref(cs_menu_pop, w);

        if (title) {    // scope to fire title_font dtor and pop before body
            LocalFont title_font(w, cs_title_font, cs_title_font_size);
            ImGui::OpenPopup(title);
            // Always center this window when appearing
            ImGuiViewport* vp = ImGui::GetMainViewport();
            assert(vp != nullptr);
            auto center = vp->GetCenter();
            ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, { 0.5, 0.5 });
        }
        else {
            NDLogger::cerr() << method << "NO_TITLE" << std::endl;
            return;
        }

        std::uint32_t colm_count = Static::SMRY_COLM_CNT;
        std::uint32_t col_inx = 0;
        if (ImGui::BeginPopupModal(title, nullptr, window_flags)) {
            LocalFont body_font(w, cs_body_font, cs_body_font_size);
            smry_tbl_vars.smry_handle = bulk.get_handle(query_id);
            if (smry_tbl_vars.smry_handle == 0) {
                auto [iter, inserted] = bad_handle_map.insert(std::make_pair(query_id, 1));
                if (!inserted)
                    iter->second++;
                return;
            }
            if (ImGui::BeginTable(query_id, (int)colm_count, table_flags)) {
                for (col_inx = 0; col_inx < colm_count; col_inx++) {
                    ImGui::TableSetupColumn(Static::duck_table_summary_colm_names[col_inx]);
                }
                /* TODO: possible reenable: would only work if this window non modal
                if (smry_tbl_vars.menupop_data_ref)
                    render_menu_pop_item(w); */

                ImGui::TableHeadersRow();
                std::uint32_t row_count{ 0 };
                bulk.get_meta_data(smry_tbl_vars.smry_handle, colm_count, row_count);
                for (smry_tbl_vars.row_inx = 0; smry_tbl_vars.row_inx < row_count; smry_tbl_vars.row_inx++) {
                    ImGui::TableNextRow();
                    for (col_inx = 0; col_inx < colm_count; col_inx++) {
                        ImGui::TableSetColumnIndex(col_inx);
                        const char* endchar = bulk.get_datum(smry_tbl_vars.smry_handle, col_inx, smry_tbl_vars.row_inx);
                        if (endchar) {
                            ImGui::TextUnformatted(bulk.buffer, endchar);
                        }
                        else {
                            ImGui::TextUnformatted(bulk.buffer);
                        }
                    }
                }
                ImGui::EndTable();
            }
            ImGui::Separator();
        }
        {   // Local scope so we're poppped before ImGui::EndPopup()
            LocalFont button_font(w, cs_button_font, cs_button_font_size);

            // Note we do not invoke pop_widget() here as we're
            // rendering, and that would change the stack while
            // the topmost render method is iterating over it.
            // Instead we add it to the list of pending_pops
            // so top level render will invoke pop_widget for us.
            // NB we pop_widget asymmetrically with an rname,
            // not a widget_id
            if (ImGui::Button(Static::ok_cs)) {
                ImGui::CloseCurrentPopup();
                pending_pops.push_back(DuckTableSummaryModal);
            }
            ImGui::SetItemDefaultFocus();
            ImGui::SameLine();
            if (ImGui::Button(Static::cancel_cs)) {
                ImGui::CloseCurrentPopup();
                pending_pops.push_back(DuckTableSummaryModal);
            }
        }
        ImGui::EndPopup();
    }

    void render_loading_modal(WidgetPtr w) {
        const static char* method = "NDContext::render_loading_modal: ";

        static ImVec2 position = { 0.5, 0.5 };
        const char* title = cspec_string(cs_title, w->cspec_str, method);
        LocalFont title_font(w, cs_title_font, cs_title_font_size);
        ImGui::OpenPopup(title);
        // Always center this window when appearing
        ImGuiViewport* vp = ImGui::GetMainViewport();
        assert(vp != nullptr);
        auto center = vp->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, position);
        // Get the text list
        DataRef* str_vec_data_ref = cspec_data_ref(cs_cname, w);
        assert(str_vec_data_ref != nullptr);
        assert(str_vec_data_ref->tipe == cdStrVec);

        if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            {   // local scope for LocalFont so it pops before ImGui::EndPopup()
                LocalFont body_font(w, cs_body_font, cs_body_font_size);
                StrInx sinx{ str_vec_data_ref->ref_inx };
                for (uint32_t i = 0; i < str_vec_data_ref->size; i++) {
                    const char* text = data_lay_cache.get_string_value(sinx);
                    if (text) {
                        ImGui::TextUnformatted(text);
                    }
                    sinx++;
                }
                cspec_int(cs_spinner_radius, w->cspec_int, &sp_vars.radius);
                cspec_int(cs_spinner_thickness, w->cspec_int, &sp_vars.thickness);
                if (!Spinner(Static::i_am_loading_spinner_cs, sp_vars)) {
                    // TODO: spinner always fails IsClippedEx on first render
                    NDLogger::cout() << method << "SPINNER_FAIL" << std::endl;
                }
            }
            ImGui::EndPopup();
        }
    }

    void render_window(WidgetPtr w) {
        const static char* method = "NDContext::render_window: ";
        static int default_window_flags = ImGuiWindowFlags_None; //  AlwaysAutoResize;

        LocalFont title_font(w, cs_title_font, cs_title_font_size);
        const char* title = cspec_string(cs_title, w->cspec_str, method);
        int window_flags = default_window_flags;
        cspec_int(cs_window_flags, w->cspec_int, &window_flags);

        // For cspec:close_button, a simple true/false does not suffice.
        // We need to know if attribute was present in the JSON. bool*
        // ret val tells us that...
        bool* cb_ptr = cspec_bool(cs_close_button, w->cspec_bool);
        if (ImGui::Begin(title, cb_ptr, window_flags)) {
            render_menu_bar(w);
            for (int inx = 0; inx < w->children.size(); inx++) {
                dispatch_render(w->children[inx]);
            }
        }
        // https://github.com/ocornut/imgui/issues/6683
        // We always need a matching End() even if Begin() rets false
        ImGui::End();
        if (cb_ptr != nullptr && !*cb_ptr) {
            // top right close button clicked, so rm self from render stack
            pending_pops.push_back(w->rname);
            // restore close button to open state so we don't 
            // self pop after next push
            *cb_ptr = true;
        }
    }

    void render_live_prices_plot(WidgetPtr w) {
        const static char* method = "NDContext::render_live_prices_plot: ";
        static ImPlotShadedFlags default_shaded_plot_flags{ 0 };

        const char* title = cspec_string(cs_title, w->cspec_str, method);
        const char* xtitle = cspec_string(cs_xtitle, w->cspec_str, method);
        const char* ytitle = cspec_string(cs_ytitle, w->cspec_str, method);

        // default height is -1: fit to container
        live_px_plot_vars.plot_size.y = -1;

        // if plot has cspec:line_height then fixed height
        live_px_plot_vars.line_height = 10;
        if (cspec_int(cs_line_height, w->cspec_int, &live_px_plot_vars.line_height) != nullptr) {
            live_px_plot_vars.plot_size.y = ImGui::GetTextLineHeight() * live_px_plot_vars.line_height;
        }

        if (ImPlot::BeginPlot(title, live_px_plot_vars.plot_size)) {
            ImPlot::SetupAxes(xtitle, ytitle, ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            ImPlot::SetupAxesLimits(live.records.min._x, live.records.max._x, 
                                            live.records.min._y, live.records.max._y);
            ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
            ImPlot::GetStyle().UseLocalTime = true;
            ImPlot::GetStyle().UseISO8601 = true;

            ImPlot::SetupAxisFormat(ImAxis_Y1, "$%.2f");

            ImPlot::SetupAxisLimits(ImAxis_X1, live.records.min._x, live.records.max._x, ImGuiCond_Always);
            ImPlot::SetupAxisLimits(ImAxis_Y1, live.records.min._y, live.records.max._y);

            for (auto tkit = live.ticker_list.begin(); tkit != live.ticker_list.end(); ++tkit) {
                // using the ticker_list StringVec to locate the live slots..
                if (!live.find_ticker(tkit->c_str(), live_px_plot_vars.ticker_inx))
                    continue;
                MidRingBufPtr& ring{ live.records.ring_buf[live_px_plot_vars.ticker_inx] };

                // skip if less than two data points
                if (ring->buffer.size() < 2) {
                    continue;
                }
                live_px_plot_vars.spec.Offset = ring->offset;
                live_px_plot_vars.spec.Stride = sizeof(NDPoint);
                ImPlot::PlotStairs(tkit->c_str(), &ring->buffer[0]._x, &ring->buffer[0]._y,
                                                ring->buffer.size(), live_px_plot_vars.spec);
            }
            ImPlot::EndPlot();
        }
    }

    void render_shaded_plot(WidgetPtr w) {
        const static char* method = "NDContext::render_shaded_plot: ";

        const char* title = cspec_string(cs_title, w->cspec_str, method);

        // See enum ImPlotShadedFlags: there is only default
        // enable cspec setting of shaded when there is a real choice
        // cspec_int(cs_shaded_plot_flags, w->cspec_int, &shaded_plot_flags);
        int shaded_plot_flags = 0;
                
        sh_pl_vars.plot_size.y = -1;    // default height is -1: fit to container
        sh_pl_vars.xtime = false;       // assume X axis not time/data
        sh_pl_vars.ytime = false;       // assume Y axis not time/data
        sh_pl_vars.local_time = false;  // local tz
        sh_pl_vars.iso_time = false;    // use US style middle endian date fmt
        sh_pl_vars.xformat = nullptr;   // eg "$%.2f" for 2DP
        sh_pl_vars.yformat = nullptr;   // eg "$%.2f" for 2DP
        sh_pl_vars.xscaling = nullptr;

        // if plot has cspec:line_height then fixed height
        sh_pl_vars.line_height = 10;
        if (cspec_int(cs_line_height, w->cspec_int, &sh_pl_vars.line_height) != nullptr) {
            sh_pl_vars.plot_size.y = ImGui::GetTextLineHeight() * sh_pl_vars.line_height;
        }

        // now we get hold of value cspecs
        cspec_bool(cs_show_lines, w->cspec_bool, &sh_pl_vars.show_lines);
        cspec_bool(cs_show_fills, w->cspec_bool, &sh_pl_vars.show_fills);
        cspec_bool(cs_show_scatter, w->cspec_bool, &sh_pl_vars.show_scatter);
        cspec_bool(cs_xtime, w->cspec_bool, &sh_pl_vars.xtime);
        cspec_bool(cs_ytime, w->cspec_bool, &sh_pl_vars.ytime);
        cspec_bool(cs_local_time, w->cspec_bool, &sh_pl_vars.local_time);
        cspec_bool(cs_iso_time, w->cspec_bool, &sh_pl_vars.iso_time);
        sh_pl_vars.xformat = (char*)cspec_string(cs_xformat, w->cspec_str, nullptr);
        sh_pl_vars.yformat = (char*)cspec_string(cs_yformat, w->cspec_str, nullptr);

        // now the addr cspecs
        DataRef* result_set_data_ref = cspec_data_ref(cs_query_id, w);
        assert(result_set_data_ref != nullptr);
        sh_pl_vars.query_id = (char*)data_lay_cache.get_string_value(result_set_data_ref->addr_inx);
        sh_pl_vars.handle = bulk.get_handle(sh_pl_vars.query_id);

        DataRef* x_data_ref = cspec_data_ref(cs_xname, w);
        DataRef* y_data_ref = cspec_data_ref(cs_yname, w);
        assert(x_data_ref != nullptr);
        assert(y_data_ref != nullptr);

        // StrInx xinx{ x_data_ref->ref_inx };
        sh_pl_vars.x_col_name = (char*)data_lay_cache.get_string_value(StrInx(x_data_ref->ref_inx));

        // TODO: extend for multiple y plots
        // StrInx yinx{ y_data_ref->ref_inx };
        // const char* y_col_name = data_lay_cache.get_string_value(yinx);
        sh_pl_vars.y_col_name = (char*)data_lay_cache.get_string_value(StrInx(y_data_ref->ref_inx));

        // does the X axis have a scale factor?
        // NB it is an optional addr cspec
        DataRef* xscaling_data_ref = cspec_data_ref(cs_xscaling, w);
        if (xscaling_data_ref != nullptr) {
            DoubleInx dinx{ xscaling_data_ref->ref_inx };
            sh_pl_vars.xscaling = data_lay_cache.get_double_value(dinx);
        }

        // get ranges from bulk cache: we call get_meta_data() first to
        // prime metadata cache as does render_bulk_table().
        if (!bulk.get_meta_data(sh_pl_vars.handle, sh_pl_vars.col_count, sh_pl_vars.row_count))
            return;

        if (!bulk.get_min_max(sh_pl_vars.handle, sh_pl_vars.x_col_name,
                sh_pl_vars.xmin_dbl, sh_pl_vars.xmax_dbl, sh_pl_vars.xscaling) ||
            !bulk.get_min_max(sh_pl_vars.handle, sh_pl_vars.y_col_name, 
                sh_pl_vars.ymin_dbl, sh_pl_vars.ymax_dbl, nullptr))
            return;

        sh_pl_vars.offset = 0;

        XYRange* range{ 0 };
        if (ImPlot::BeginPlot(title, sh_pl_vars.plot_size)) {
            ImPlot::SetupAxes(sh_pl_vars.x_col_name, sh_pl_vars.y_col_name,
                                ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            ImPlot::SetupAxesLimits(sh_pl_vars.xmin_dbl, sh_pl_vars.xmax_dbl,
                                        sh_pl_vars.ymin_dbl, sh_pl_vars.ymax_dbl);

            if (sh_pl_vars.xtime)
                ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
            if (sh_pl_vars.ytime)
                ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Time);
            if (sh_pl_vars.local_time)
                ImPlot::GetStyle().UseLocalTime = true;
            if (sh_pl_vars.iso_time)
                ImPlot::GetStyle().UseISO8601 = true;
            if (sh_pl_vars.xformat != nullptr)
                ImPlot::SetupAxisFormat(ImAxis_X1, sh_pl_vars.xformat);
            if (sh_pl_vars.yformat != nullptr)
                ImPlot::SetupAxisFormat(ImAxis_Y1, sh_pl_vars.yformat);

            ImPlot::SetupAxisLimits(ImAxis_X1, sh_pl_vars.xmin_dbl, sh_pl_vars.xmax_dbl /*, ImGuiCond_Always */);
            ImPlot::SetupAxisLimits(ImAxis_Y1, sh_pl_vars.xmin_dbl, sh_pl_vars.xmax_dbl);

            if (sh_pl_vars.show_fills) {
                sh_pl_vars.spec.Flags = shaded_plot_flags;
                sh_pl_vars.spec.FillAlpha = 0.25f;
                range = bulk.init_xy_range(sh_pl_vars.handle, sh_pl_vars.x_col_name, sh_pl_vars.y_col_name, sh_pl_vars.offset, sh_pl_vars.row_count);
                range = bulk.next_xy_range(range, sh_pl_vars.xscaling);
                while (range != nullptr) {
                    ImPlot::PlotShaded(title, range->xdata, range->ydata, range->plot_count, range->ydata[0], sh_pl_vars.spec);
                    range = bulk.next_xy_range(range, sh_pl_vars.xscaling);
                }
            }
            // Lines on top of fills
            if (sh_pl_vars.show_lines) {
                sh_pl_vars.spec.Flags = shaded_plot_flags;
                range = bulk.init_xy_range(sh_pl_vars.handle, sh_pl_vars.x_col_name, sh_pl_vars.y_col_name, sh_pl_vars.offset, sh_pl_vars.row_count);
                range = bulk.next_xy_range(range, sh_pl_vars.xscaling);
                while (range != nullptr) {
                    ImPlot::PlotLine(title, range->xdata, range->ydata, range->plot_count);
                    range = bulk.next_xy_range(range, sh_pl_vars.xscaling);
                }
            }
            // Scatter on top of lines
            if (sh_pl_vars.show_scatter) {
                sh_pl_vars.spec.Flags = shaded_plot_flags;
                range = bulk.init_xy_range(sh_pl_vars.handle, sh_pl_vars.x_col_name, sh_pl_vars.y_col_name, sh_pl_vars.offset, sh_pl_vars.row_count);
                range = bulk.next_xy_range(range, sh_pl_vars.xscaling);
                while (range != nullptr) {
                    ImPlot::PlotScatter(title, range->xdata, range->ydata, range->plot_count);
                    range = bulk.next_xy_range(range, sh_pl_vars.xscaling);
                }
            }
            // any child Curves...
            for (int inx = 0; inx < w->children.size(); inx++) {
                dispatch_render(w->children[inx]);
            }
            ImPlot::EndPlot();
        }
    }

    void render_curve(WidgetPtr w) {
        const static char* method = "NDContext::render_curve: ";

        const char* title = cspec_string(cs_title, w->cspec_str, method);

        // See enum ImPlotShadedFlags: there is only default
        // enable cspec setting of shaded when there is a real choice
        // cspec_int(cs_shaded_plot_flags, w->cspec_int, &shaded_plot_flags);
        int shaded_plot_flags = 0;

        pl_cv_vars.plot_size.y = -1;    // default height is -1: fit to container
        pl_cv_vars.xtime = false;       // assume X axis not time/data
        pl_cv_vars.ytime = false;       // assume Y axis not time/data
        pl_cv_vars.local_time = false;  // local tz
        pl_cv_vars.iso_time = false;    // use US style middle endian date fmt
        pl_cv_vars.xformat = nullptr;   // eg "$%.2f" for 2DP
        pl_cv_vars.yformat = nullptr;   // eg "$%.2f" for 2DP
        pl_cv_vars.xscaling = nullptr;

        // now we get hold of value cspecs
        cspec_bool(cs_show_lines, w->cspec_bool, &pl_cv_vars.show_lines);
        cspec_bool(cs_show_fills, w->cspec_bool, &pl_cv_vars.show_fills);
        cspec_bool(cs_show_scatter, w->cspec_bool, &pl_cv_vars.show_scatter);
        cspec_bool(cs_xtime, w->cspec_bool, &pl_cv_vars.xtime);
        cspec_bool(cs_ytime, w->cspec_bool, &pl_cv_vars.ytime);
        cspec_bool(cs_local_time, w->cspec_bool, &pl_cv_vars.local_time);
        cspec_bool(cs_iso_time, w->cspec_bool, &pl_cv_vars.iso_time);

        // now the addr cspecs
        DataRef* result_set_data_ref = cspec_data_ref(cs_query_id, w);
        assert(result_set_data_ref != nullptr);
        const char* query_id = data_lay_cache.get_string_value(result_set_data_ref->addr_inx);
        RSHandle handle = bulk.get_handle(query_id);

        DataRef* x_data_ref = cspec_data_ref(cs_xname, w);
        DataRef* y_data_ref = cspec_data_ref(cs_yname, w);
        assert(x_data_ref != nullptr);
        assert(y_data_ref != nullptr);

        StrInx xinx{ x_data_ref->ref_inx };
        const char* x_col_name = data_lay_cache.get_string_value(xinx);

        // TODO: extend for multiple y plots
        StrInx yinx{ y_data_ref->ref_inx };
        const char* y_col_name = data_lay_cache.get_string_value(yinx);

        // does the X axis have a scale factor?
        DataRef* xscaling_data_ref = cspec_data_ref(cs_xscaling, w);
        if (xscaling_data_ref != nullptr) {
            DoubleInx dinx{ xscaling_data_ref->ref_inx };
            pl_cv_vars.xscaling = data_lay_cache.get_double_value(dinx);
        }

        // get ranges from bulk cache: we call get_meta_data() first to
        // prime metadata cache as does render_bulk_table().
        if (!bulk.get_meta_data(handle, pl_cv_vars.col_count, pl_cv_vars.row_count))
            return;

        if (!bulk.get_min_max(handle, x_col_name, pl_cv_vars.xmin_dbl, pl_cv_vars.xmax_dbl, pl_cv_vars.xscaling) ||
            !bulk.get_min_max(handle, y_col_name, pl_cv_vars.ymin_dbl, pl_cv_vars.ymax_dbl, nullptr))
            return;

        pl_cv_vars.offset = 0;

        XYRange* range{ 0 };

        if (pl_cv_vars.show_fills) {
            pl_cv_vars.spec.Flags = shaded_plot_flags;
            pl_cv_vars.spec.FillAlpha = 0.25f;
            range = bulk.init_xy_range(handle, x_col_name, y_col_name, pl_cv_vars.offset, pl_cv_vars.row_count);
            range = bulk.next_xy_range(range, pl_cv_vars.xscaling);
            while (range != nullptr) {
                ImPlot::PlotShaded(title, range->xdata, range->ydata, range->plot_count, range->ydata[0], sh_pl_vars.spec);
                range = bulk.next_xy_range(range, pl_cv_vars.xscaling);
            }
        }
        // Lines on top of fills
        if (pl_cv_vars.show_lines) {
            pl_cv_vars.spec.Flags = shaded_plot_flags;
            range = bulk.init_xy_range(handle, x_col_name, y_col_name, sh_pl_vars.offset, pl_cv_vars.row_count);
            range = bulk.next_xy_range(range, pl_cv_vars.xscaling);
            while (range != nullptr) {
                ImPlot::PlotLine(title, range->xdata, range->ydata, range->plot_count);
                range = bulk.next_xy_range(range, pl_cv_vars.xscaling);
            }
        }
        // Scatter on top of lines
        if (pl_cv_vars.show_scatter) {
            pl_cv_vars.spec.Flags = shaded_plot_flags;
            range = bulk.init_xy_range(handle, x_col_name, y_col_name, pl_cv_vars.offset, pl_cv_vars.row_count);
            range = bulk.next_xy_range(range, pl_cv_vars.xscaling);
            while (range != nullptr) {
                ImPlot::PlotScatter(title, range->xdata, range->ydata, range->plot_count);
                range = bulk.next_xy_range(range, pl_cv_vars.xscaling);
            }
        }
    }

    void render_plot_hover(WidgetPtr w) {
        const static char* method = "NDContext::render_plot_hover: ";

        const char* title = cspec_string(cs_title, w->cspec_str, method);

        // if we arrive in this render method we know that render_shaded_plot()
        // is below us on the stack, ergo we can rely on ShadedPlotLocals...
        pl_hv_vars.draw_list = ImPlot::GetPlotDrawList();
        pl_hv_vars.half_width = (sh_pl_vars.xmax_dbl - sh_pl_vars.xmin_dbl) / 100.0;
        pl_hv_vars.plot_posn = ImPlot::GetPlotPos();
        pl_hv_vars.plot_size = ImPlot::GetPlotSize();
        pl_hv_vars.hover_row = -1;

        if (ImPlot::IsPlotHovered()) {
            pl_hv_vars.mouse = ImPlot::GetPlotMousePos();
            pl_hv_vars.mouse.x = std::floor(pl_hv_vars.mouse.x);
            pl_hv_vars.mouse.y = 500.0 * std::round(pl_hv_vars.mouse.y / 500.0);
            pl_hv_vars.top_left = ImPlot::PlotToPixels(pl_hv_vars.mouse.x - pl_hv_vars.half_width, pl_hv_vars.plot_posn.y);
            pl_hv_vars.btm_rite = ImPlot::PlotToPixels(pl_hv_vars.mouse.x + pl_hv_vars.half_width, pl_hv_vars.plot_posn.y + pl_hv_vars.plot_size.y/2.0);

            ImPlot::PushPlotClipRect();
            pl_hv_vars.draw_list->AddRectFilled(pl_hv_vars.top_left, pl_hv_vars.btm_rite, pl_hv_vars.rect_color);
            ImPlot::PopPlotClipRect();

            XYRange* range = bulk.init_xy_range(sh_pl_vars.handle, sh_pl_vars.x_col_name, sh_pl_vars.y_col_name, sh_pl_vars.offset, sh_pl_vars.row_count);
            range = bulk.next_xy_range(range, sh_pl_vars.xscaling);
            // assuming monotonically ascending
            pl_hv_vars.xscale = 1.0;
            if (sh_pl_vars.xscaling != nullptr)
                pl_hv_vars.xscale = *sh_pl_vars.xscaling;
            while (range != nullptr) {
                if (pl_hv_vars.mouse.x >= range->xdata[0] && pl_hv_vars.mouse.x <= range->xdata[range->plot_count-1]) {
                    for (uint32_t inx = 0; inx < range->plot_count; inx++) {
                        pl_hv_vars.xscaled = pl_hv_vars.mouse.x / pl_hv_vars.xscale;
                        pl_hv_vars.xlo = (pl_hv_vars.xscaled - 5.0) * pl_hv_vars.xscale;
                        pl_hv_vars.xhi = (pl_hv_vars.xscaled + 5.0) * pl_hv_vars.xscale;
                        // wondering about the -1: see the bottom of bulk.next_xy_range()
                        if (range->ydata[inx] == pl_hv_vars.mouse.y &&
                                range->xdata[inx] >= pl_hv_vars.xlo && range->xdata[inx] <= pl_hv_vars.xhi) {
                            pl_hv_vars.hover_row = (range->chunk_index - 1) * CHUNK_SIZE + inx;
                            // NB comment this in to debug and you're crossing the wasm/JS boundary
                            // on the render hotpath, and that's vv expensive!
                            // printf("hover_row(%d)\n", pl_hv_vars.hover_row);
                            range = nullptr;
                            break;
                        }
                    }
                }
                range = bulk.next_xy_range(range, sh_pl_vars.xscaling);
            }
            if (pl_hv_vars.hover_row != -1) {
                StringVec& col_names{ bulk.get_col_names(sh_pl_vars.handle) };
                ImGui::BeginTooltip();
                for (uint32_t inx = 0; inx < col_names.size(); inx++) {
                    std::string& col_name{ col_names.at(inx) };
                    const char* endchar = bulk.get_datum(sh_pl_vars.handle, inx, pl_hv_vars.hover_row);
                    if (endchar != nullptr) {
                        ImGui::Text("%s: ", col_name.c_str());
                        ImGui::SameLine();
                        ImGui::TextUnformatted(bulk.buffer, endchar);
                    }
                    else {
                        ImGui::Text("%s: %s", col_name.c_str(), bulk.buffer);
                    }
                }
                ImGui::EndTooltip();
            }
        }
    }

    void render_bulk_table(WidgetPtr w) {
        const static char* method = "NDContext::render_table: ";

        static int default_table_flags = ImGuiTableFlags_BordersOuter | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;

        const char* title = cspec_string(cs_title, w->cspec_str, method);
        int table_flags = default_table_flags;
        cspec_int(cs_table_flags, w->cspec_int, &table_flags);

        // have we specified a selectable col in cspec? 
        bulk_tbl_vars.selection_col = -1;
        cspec_int(cs_selectable_col, w->cspec_int, &bulk_tbl_vars.selection_col);

        DataRef* result_set_data_ref = cspec_data_ref(cs_query_id, w);
        assert(result_set_data_ref != nullptr);
        const char* query_id = data_lay_cache.get_string_value(result_set_data_ref->addr_inx);

        // NB cspec:menupop is optional
        bulk_tbl_vars.menupop_data_ref = cspec_data_ref(cs_menu_pop, w);

        // TODO: recode bulk.get_meta_data() to lazy load and report geom.
        // API wise it's a bit clunky and needs a refactor.
        std::uint32_t colm_count = 0;
        std::uint32_t row_count = 0;
        bulk_tbl_vars.col_inx = 0;
        bulk_tbl_vars.row_inx = 0;
        {
            LocalFont body_font(w, cs_body_font, cs_body_font_size);
            bulk_tbl_vars.handle = bulk.get_handle(query_id);
            if (bulk_tbl_vars.handle == 0) {
                auto [iter, inserted] = bad_handle_map.insert(std::make_pair(query_id, 1));
                if (!inserted)
                    iter->second++;
                return;
            }
            if (bulk_tbl_vars.selection_col != -1) {
                // cspec:selectable_col was supplied, but have we set it in the bulk table?
                // NB we only want to set it once as it's a cspec val that won't change,
                // unlike selected_row and selected_key
                bulk_tbl_vars.selection_col_ptr = bulk.get_selection_col(bulk_tbl_vars.handle);
                if (bulk_tbl_vars.selection_col_ptr != nullptr &&
                                (int32_t)(*bulk_tbl_vars.selection_col_ptr) != bulk_tbl_vars.selection_col) {
                    bulk.set_selection_col(bulk_tbl_vars.handle, bulk_tbl_vars.selection_col);
                }
            }

            // bulk.get_meta_data() populates the metadata on first invoke
            // TODO: mv metadata population off the hotpath
            if (!bulk.get_meta_data(bulk_tbl_vars.handle, colm_count, row_count)) {
                NDLogger::cout() << method << "GET_META_DATA_FAIL for QID: " << query_id << std::endl;
                return;
            }
            // is there a selected row ?
            bulk_tbl_vars.selected_row_ptr = bulk.get_selected_row(bulk_tbl_vars.handle);
            if (bulk_tbl_vars.selected_row_ptr != nullptr) {
                bulk_tbl_vars.selected_row = *bulk_tbl_vars.selected_row_ptr;
            }
            else {
                bulk_tbl_vars.selected_row = -1;
            }

            StringVec& colm_names = bulk.get_col_names(bulk_tbl_vars.handle);
            if (ImGui::BeginTable(title, (int)colm_count, table_flags)) {
                if (bulk_tbl_vars.menupop_data_ref != nullptr && ImGui::GetCurrentTable() != nullptr) {
                    ImGui::GetCurrentTable()->DisableDefaultContextMenu = true;
                }
                ImGui::TableSetupScrollFreeze(1, 1);
                for (bulk_tbl_vars.col_inx = 0; bulk_tbl_vars.col_inx < colm_count; bulk_tbl_vars.col_inx++) {
                    ImGui::TableSetupColumn(colm_names[bulk_tbl_vars.col_inx].c_str(), ImGuiTableColumnFlags_None);
                }
                ImGui::TableHeadersRow();
                ImGuiListClipper clipper;
                clipper.Begin((int)row_count, -1.0f);
                while (clipper.Step()) {
                    for (bulk_tbl_vars.row_inx = clipper.DisplayStart; bulk_tbl_vars.row_inx < clipper.DisplayEnd; bulk_tbl_vars.row_inx++) {
                        ImGui::TableNextRow();
                        for (bulk_tbl_vars.col_inx = 0; bulk_tbl_vars.col_inx < colm_count; bulk_tbl_vars.col_inx++) {
                            if (ImGui::TableSetColumnIndex(bulk_tbl_vars.col_inx)) {
                                const char* endchar = bulk.get_datum(bulk_tbl_vars.handle, bulk_tbl_vars.col_inx, bulk_tbl_vars.row_inx);
                                // Use am ImGui::Selectable in the cell as this is selection col
                                if ((int32_t)bulk_tbl_vars.col_inx == bulk_tbl_vars.selection_col) {
                                    if (endchar != nullptr) {
                                        std::string_view view(bulk.buffer, endchar - bulk.buffer);
                                        bulk_tbl_vars.fmt_result = fmt::format_to_n(bulk_tbl_vars.string_buffer, STR_BUF_LEN, Static::selectable_col_fmt_cs,
                                            view, bulk_tbl_vars.col_inx, bulk_tbl_vars.row_inx);
                                    }
                                    else {
                                        bulk_tbl_vars.fmt_result = fmt::format_to_n(bulk_tbl_vars.string_buffer, STR_BUF_LEN, Static::selectable_col_fmt_cs,
                                            bulk.buffer, bulk_tbl_vars.col_inx, bulk_tbl_vars.row_inx);
                                    }
                                    if (ImGui::Selectable(bulk_tbl_vars.string_buffer, 
                                                            (bulk_tbl_vars.row_inx == bulk_tbl_vars.selected_row),
                                                                            ImGuiSelectableFlags_SpanAllColumns)) {
                                        bulk.set_selected_row(bulk_tbl_vars.handle, bulk_tbl_vars.row_inx);
                                    }
                                }
                                else {  // not selectable col, so use ImGui::TextUnformatted
                                    if (endchar != nullptr) {
                                        ImGui::TextUnformatted(bulk.buffer, endchar);
                                    }
                                    else {
                                        ImGui::TextUnformatted(bulk.buffer);
                                    }
                                }
                            }
                        }
                    }
                }
                // If any of the table header logic invoked above has invoked 
                // TableOpenContextMenu(), and we have a cspec:menupop, then
                // go ahead and render the popup menu
                if (bulk_tbl_vars.menupop_data_ref != nullptr && ImGui::GetCurrentTable()->IsContextPopupOpen) {
                    if (render_menu_pop_item(w, bulk_tbl_vars.menupop_data_ref)) {
                        mem_edit_memo.data_ref_map[cs_query_id] = result_set_data_ref;
                    }
                }
                ImGui::EndTable();
            }
        }
    }

    void render_live_table(WidgetPtr w) {
        const static char* method = "NDContext::render_live_table: ";

        static int default_table_flags = ImGuiTableFlags_BordersOuter | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;

        const char* title = cspec_string(cs_title, w->cspec_str, method);
        live_tbl_vars.table_flags = default_table_flags;
        cspec_int(cs_table_flags, w->cspec_int, &live_tbl_vars.table_flags);

        live_tbl_vars.line_height = 4;
        cspec_int(cs_line_height, w->cspec_int, &live_tbl_vars.line_height);

        live_tbl_vars.size[1] = ImGui::GetTextLineHeight() * live_tbl_vars.line_height;

        live_tbl_vars.ticker_list_data_ref = cspec_data_ref(cs_cname, w);
        assert(live_tbl_vars.ticker_list_data_ref->tipe == cdStrVec);
        assert(live_tbl_vars.ticker_list_data_ref->size < live.records.record_count);

        // NB cspec:menupop is optional
        live_tbl_vars.menupop_data_ref = cspec_data_ref(cs_menu_pop, w);

        // How big is live table?
        // Rows: live.ticker_count() rows
        // Columns: live.records.col_count columns

        if (w->buffer_not_set()) {
            // If buffer not populated, we must memoise the formats, the transforms and the tickers.
            // Formats and xforms first as there's one of each per col. So, given three cols, we'll
            // have three fmt str ptrs, three xform enums, then N ticker str ptrs

            // Formats first: use cspec:formats if supplied, otherwise use defaults.
            // did we get a cspec:formats? If so, cp fmts into buffer
            DataRef* formats_list_data_ref = cspec_data_ref(cs_formats, w);
            if (formats_list_data_ref != nullptr) {
                StrInx finx{ formats_list_data_ref->ref_inx };
                for (live_tbl_vars.count = 0; live_tbl_vars.count < live.records.col_count; live_tbl_vars.count++) {
                    w->append_buffer(data_lay_cache.get_string_value(finx));
                    finx++;
                }
            }
            else {
                for (live_tbl_vars.count = 0; live_tbl_vars.count < live.records.col_count; live_tbl_vars.count++) {
                    w->append_buffer(Static::default_format_cs);
                }
            }

            // Now do the xforms
            DataRef* xforms_list_data_ref = cspec_data_ref(cs_xforms, w);
            if (xforms_list_data_ref != nullptr) {
                StrInx xinx{ xforms_list_data_ref->ref_inx };
                for (live_tbl_vars.count = 0; live_tbl_vars.count < xforms_list_data_ref->size; live_tbl_vars.count++) {
                    live_tbl_vars.xform = (char*)data_lay_cache.get_string_value(xinx);
                    // live_tbl_vars.dbl_xform = DblXformFromString(live_tbl_vars.xform);
                    // live_tbl_vars.dbl_xform is a uint32_t, so when we cast to char*
                    // we change size on win32, but not wasm
                    w->append_buffer((char*)(live_tbl_vars.xform));
                    xinx++;
                }
            }
            else {
                for (live_tbl_vars.count = 0; live_tbl_vars.count < live.records.col_count; live_tbl_vars.count++) {
                    w->append_buffer(Static::empty_cs);
                }
            }

            // Finally, memoise the tickers
            StrInx tinx{ live_tbl_vars.ticker_list_data_ref->ref_inx };
            for (live_tbl_vars.count = 0; live_tbl_vars.count < live_tbl_vars.ticker_list_data_ref->size; live_tbl_vars.count++) {
                w->append_buffer(data_lay_cache.get_string_value(tinx));
                tinx++;
            }
        }
        // NB we're doing ptr arithmetic here, and all ptrs are the same size!
        live_tbl_vars.format_list = (char**)w->buffer;
        live_tbl_vars.xform_list = (char**)(live_tbl_vars.format_list + live.records.col_count);
        live_tbl_vars.ticker_list = (char**)(live_tbl_vars.xform_list + live.records.col_count);

        // get hold of up and down counts from live cache
        live_tbl_vars.up_count = (uint32_t*)live.records.get_field(-1);
        live_tbl_vars.down_count = (uint32_t*)live.records.get_field(-2);

        live_tbl_vars.row_inx = 0; {
            LocalFont body_font(w, cs_body_font, cs_body_font_size);
            if (ImGui::BeginTable(title, (int)live.records.col_count, live_tbl_vars.table_flags, live_tbl_vars.size)) {
                if (live_tbl_vars.menupop_data_ref != nullptr && ImGui::GetCurrentTable() != nullptr) {
                    ImGui::GetCurrentTable()->DisableDefaultContextMenu = true;
                }
                for (live_tbl_vars.col_inx = 0; live_tbl_vars.col_inx < live.records.col_count; live_tbl_vars.col_inx++) {
                    ImGui::TableSetupColumn(live.records.field_names[live_tbl_vars.col_inx].c_str(), ImGuiTableColumnFlags_None);
                }
                ImGui::TableHeadersRow();
                ImGuiListClipper clipper;
                clipper.Begin((int)live.ticker_count(), -1.0f);
                while (clipper.Step()) {
                    for (live_tbl_vars.row_inx = clipper.DisplayStart; live_tbl_vars.row_inx < clipper.DisplayEnd; live_tbl_vars.row_inx++) {
                        ImGui::TableNextRow();
                        if (live_tbl_vars.up_count[live_tbl_vars.row_inx] > 0) {
                            live_tbl_vars.greenish.y = (1.0f * live_tbl_vars.up_count[live_tbl_vars.row_inx]) / (float)live.records.flash_ticks;
                            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(live_tbl_vars.greenish));
                        }
                        else if (live_tbl_vars.down_count[live_tbl_vars.row_inx] > 0) {
                            live_tbl_vars.reddish.z = (1.0f * live_tbl_vars.down_count[live_tbl_vars.row_inx]) / (float)live.records.flash_ticks;
                            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(live_tbl_vars.reddish));
                        }

                        // get hold of the ticker symbol from the live cache
                        live_tbl_vars.ticker = live_tbl_vars.ticker_list[live_tbl_vars.row_inx];

                        // if we've exhausted all the tickers, bail out of the loop
                        // NB ImGuiListClipper cannot know exactly how many rows can be
                        // shown due to styling effects, and the fact that imgui does not
                        // "look ahead" in the interests of efficiency
                        if (live_tbl_vars.ticker == nullptr)
                            continue;

                        // use the ticker symbol to get the index into the live records
                        live.find_ticker(live_tbl_vars.ticker, live_tbl_vars.tkr_inx);
                        for (live_tbl_vars.col_inx = 0; live_tbl_vars.col_inx < live.records.col_count; live_tbl_vars.col_inx++) {

                            live_tbl_vars.format = live_tbl_vars.format_list[live_tbl_vars.col_inx];
                            live_tbl_vars.dbl_xform = DblXformFromString(live_tbl_vars.xform_list[live_tbl_vars.col_inx]);

                            if (ImGui::TableSetColumnIndex(live_tbl_vars.col_inx)) {
                                switch (live.records.field_types[live_tbl_vars.col_inx]) {
                                case cdStr:
                                    live_tbl_vars.string_fields = (char*)live.records.get_field(live_tbl_vars.col_inx);
                                    ImGui::TextUnformatted(live_tbl_vars.string_fields + (8 * live_tbl_vars.tkr_inx));
                                    break;
                                case cdDouble:
                                    live_tbl_vars.double_fields = (double*)live.records.get_field(live_tbl_vars.col_inx);
                                    switch (live_tbl_vars.dbl_xform) {
                                    case Secs:
                                        live_tbl_vars.fmt_result = fmt::format_to_n(live_tbl_vars.string_buffer, STR_BUF_LEN,
                                            live_tbl_vars.format, TPSecs{ std::chrono::seconds{ (int64_t)live_tbl_vars.double_fields[live_tbl_vars.tkr_inx] }});
                                        break;
                                    case Milli:
                                        live_tbl_vars.fmt_result = fmt::format_to_n(live_tbl_vars.string_buffer, STR_BUF_LEN,
                                            live_tbl_vars.format, TPMilli{ std::chrono::milliseconds{ (int64_t)live_tbl_vars.double_fields[live_tbl_vars.tkr_inx]} });
                                        break;
                                    case Micro:
                                        live_tbl_vars.fmt_result = fmt::format_to_n(live_tbl_vars.string_buffer, STR_BUF_LEN,
                                            live_tbl_vars.format, TPMicro{ std::chrono::microseconds{ (int64_t)live_tbl_vars.double_fields[live_tbl_vars.tkr_inx]} });
                                        break;
                                    case Nano:
                                        live_tbl_vars.fmt_result = fmt::format_to_n(live_tbl_vars.string_buffer, STR_BUF_LEN,
                                            live_tbl_vars.format, TPNano{ std::chrono::nanoseconds{ (int64_t)live_tbl_vars.double_fields[live_tbl_vars.tkr_inx]} });
                                        break;
                                    case Null:
                                    case EndDblXform:
                                    default:
                                        live_tbl_vars.fmt_result = fmt::format_to_n(live_tbl_vars.string_buffer, STR_BUF_LEN,
                                            live_tbl_vars.format, live_tbl_vars.double_fields[live_tbl_vars.tkr_inx]);
                                        break;
                                    }
                                    ImGui::TextUnformatted(live_tbl_vars.string_buffer, live_tbl_vars.string_buffer +
                                        live_tbl_vars.fmt_result.size);
                                    break;
                                }
                            }
                        }
                        live_tbl_vars.tkr_inx++;
                    }
                }

                if (live_tbl_vars.menupop_data_ref != nullptr && ImGui::GetCurrentTable()->IsContextPopupOpen) {
                    if (render_menu_pop_item(w, live_tbl_vars.menupop_data_ref)) {
                        mem_edit_memo.data_ref_map[cs_cname] = live_tbl_vars.ticker_list_data_ref;
                    }
                }
                ImGui::EndTable();
            }
        }
    }

    void pre_render_memory_editor(WidgetPtr w) {
        const static char* method = "NDContext::pre_render_memory_editor: ";

        // mem_edit_memo.int_map[cs_cindex] should have column index
        // mem_edit_memo.data_ref_map[cs_query_id] should have result set data ref
        // we need to provide render_memory_editor with text:str, address:ptr and
        // size:int addr cspecs.

        // set up local data refs that will be the same whether we've
        // been raised by live or bulk tables
        mem_edit_vars.col_inx = mem_edit_memo.int_map[cs_cindex];
        mem_edit_vars.text_data_ref = cspec_data_ref(cs_text, w);
        assert(mem_edit_vars.text_data_ref != nullptr);
        mem_edit_vars.addr_data_ref = cspec_data_ref(cs_address, w);
        assert(mem_edit_vars.addr_data_ref != nullptr);
        mem_edit_vars.size_data_ref = cspec_data_ref(cs_size, w);
        assert(mem_edit_vars.size_data_ref != nullptr);

        // render_menu_pop should have recorded the result 
        // set data ref and col inx in mem_edit_memo; cs_query_id
        // if from bulk_table, and cs_cname if from live table
        if (mem_edit_memo.data_ref_map.find(cs_query_id) != mem_edit_memo.data_ref_map.end()) {         // raised by render_bulk_table()
            mem_edit_vars.result_set_data_ref = mem_edit_memo.data_ref_map[cs_query_id];
            assert(mem_edit_vars.result_set_data_ref != nullptr);
            mem_edit_vars.query_id = (char*)data_lay_cache.get_string_value(mem_edit_vars.result_set_data_ref->addr_inx);

            // Given QID we can get result handle, and then the column name
            mem_edit_vars.handle = bulk.get_handle(mem_edit_vars.query_id);
            assert(mem_edit_vars.handle != 0);
            StringVec& col_names{ bulk.get_col_names(mem_edit_vars.handle) };

            // Now we'll write into the DLC slots for MemoryEditor cspec
            // NB we're doing this once, on push_widget(), and not on every render
            data_lay_cache.update_string(mem_edit_vars.text_data_ref->ref_inx, col_names[mem_edit_vars.col_inx]);

            // now we ask bulk cache for the addr and size of the col
            Range* range = bulk.init_range(mem_edit_vars.handle,
                col_names[mem_edit_vars.col_inx].c_str(), 0, CHUNK_SIZE);
            range = bulk.next_range(range, nullptr);
            if (range == nullptr) {
                // bulk cache cannot give us a range for this col type
                // bailing here means render_memory_editor() will see previous
                // settings if any; ergo the previous col rclicked, if that
                // was a successful rclick
                return;
            }

            switch (range->col_type) {
#ifndef __EMSCRIPTEN__
            case DUCKDB_TYPE_DOUBLE:
#else
            case wdtFloat:
#endif
                data_lay_cache.update_word(mem_edit_vars.addr_data_ref->ref_inx, (size_t)range->dbldata);
                data_lay_cache.update_int(mem_edit_vars.size_data_ref->ref_inx, sizeof(double) * CHUNK_SIZE);
                break;
#ifndef __EMSCRIPTEN__
            case DUCKDB_TYPE_INTEGER:
#else
            case wdtInt:
#endif
                data_lay_cache.update_word(mem_edit_vars.addr_data_ref->ref_inx, (size_t)range->idata);
                data_lay_cache.update_int(mem_edit_vars.size_data_ref->ref_inx, sizeof(int) * CHUNK_SIZE);
                break;
            }
        }
        else {  // raised by render_live_table()
            // We have the column index in hand, so we can get the field name from live
            data_lay_cache.update_string(mem_edit_vars.text_data_ref->ref_inx, live.records.field_names[mem_edit_vars.col_inx]);
            data_lay_cache.update_word(mem_edit_vars.addr_data_ref->ref_inx, (size_t)live.records.get_field(mem_edit_vars.col_inx));
            data_lay_cache.update_int(mem_edit_vars.size_data_ref->ref_inx, sizeof(double) * live.records.record_count);
        }
    }

    void render_memory_editor(WidgetPtr w) {
        const static char* method = "NDContext::render_memory_editor: ";

        // We're here cos someone's done an action.ui_push=memory_editor_widget_id
        // That can only happen if render_table has had a menupop
        // selection, which we'll find in SummaryTableContext. The MemoryEditorContext
        // will also have been populated by render_duck_table_summary_modal.
        // imgui_club Memory Editor
        // https://github.com/ocornut/imgui_club/tree/main#imgui_memory_editor
        static struct MemoryEditor memory_editor;

        mem_edit_vars.text_data_ref = cspec_data_ref(cs_text, w);
        mem_edit_vars.title = (char*)data_lay_cache.get_string_value(StrInx(mem_edit_vars.text_data_ref->ref_inx));
        if (mem_edit_vars.title != nullptr) {
            mem_edit_vars.addr_data_ref = cspec_data_ref(cs_address, w);
            mem_edit_vars.address_ptr = data_lay_cache.get_word_value(PtrInx(mem_edit_vars.addr_data_ref->ref_inx));
            // NB size_t* MemEditLocals::address_ptr: so we could check that the init 0 ptr val
            // in DLC is in fact 0, not nullptr :) address_ptr itself should always be !nullptr
            // as compile time should have excluded a bad ref in cspec:address. If you've read
            // this far in the comment you'll figure why putting a non zero init val
            // in a data element referred to by MemoryEditor:cspec:address is a bad idea!
            // Not least because it would violate NoDOM's own notions of correct rigid
            // designator behaviour ;) Anyway, we do not check that *mem_edit_vars.address_ptr != 0,
            // namely, the DLC val has initted, because DrawWindow is graceful in the face of a nullptr,
            // and cos it only happens on win32 BB cos of the difference between win32 and web DuckDB.
            if (mem_edit_vars.address_ptr != nullptr) {
                mem_edit_vars.size_data_ref = cspec_data_ref(cs_size, w);
                mem_edit_vars.size_ptr = data_lay_cache.get_int_value(IntInx(mem_edit_vars.size_data_ref->ref_inx));
                memory_editor.DrawWindow(mem_edit_vars.title, (void*)(*mem_edit_vars.address_ptr),
                    *mem_edit_vars.size_ptr, *mem_edit_vars.address_ptr);

                if (!memory_editor.Open) {
                    // top right close clicked: rm ourselves from render stack
                    pending_pops.push_back(w->rname);
                }
            }
        }
    }

    void render_push_font(WidgetPtr w) {
        push_font(w, cs_font, cs_font_size);
    }

    void render_pop_font(WidgetPtr) {
        pop_font();
    }

    void render_begin_child(WidgetPtr w) {
        const static char* method = "NDContext::render_begin_child: ";

        // NB BeginChildWindow is a grouping mechanism, so there's no single
        // cache datum to which we refer, so no cname. However, we do look
        // require a title (for imgui ID purposes) and we can have styling
        // attributes like ImGuiChildFlags. And, most importantly, we can 
        // specify size to stop a child table pushing later sibling widgets
        // off the bottom.
        const char* title = cspec_string(cs_title, w->cspec_str, method);

        // TODO: impl ImGuiChildFlags as "child_flags"
        bg_ch_vars.child_flags = 0;
        bg_ch_vars.window_flags = 0;
        cspec_int(cs_window_flags, w->cspec_int, &bg_ch_vars.window_flags);
        cspec_float(cs_width, w->cspec_float, &bg_ch_vars.size.x);
        cspec_float(cs_height, w->cspec_float, &bg_ch_vars.size.y);

        // TODO: we're not checking the ret val to see if we
        // need to render the children. We need a way to
        // memoize the BeginChild RV on the stack...
        ImGui::BeginChild(title, bg_ch_vars.size, bg_ch_vars.child_flags, bg_ch_vars.window_flags);
    }

    void render_end_child(WidgetPtr ) {
        ImGui::EndChild();
    }

    void render_begin_group(WidgetPtr ) {
        ImGui::BeginGroup();
    }

    void render_end_group(WidgetPtr ) {
        ImGui::EndGroup();
    }

    bool is_pushed(WidgetPtr w) {
        int stack_length = (int)stack.size();
        for (int inx = 0; inx < stack_length; inx++) {
            if (stack[inx]->widget_inx == w->widget_inx)
                return true;
        }
        return false;
    }

    void push_widget(WidgetPtr w) {
        const static char* method = "NDContext::push_widget: ";
        if (!is_pushed(w)) {
            stack.push_back(w);
            dispatch_pre_render(w);
        }
        else {
            NDLogger::cerr() << method << "PUSH_FAIL widget_inx("
                << w->widget_inx << ")" << std::endl;
        }
    }

    void pop_widget(RenderMethod m) {
        const static char* method = "NDContext::pop_widget: ";
        // if rname specifies a class we check the
        //      popped widget rname
        if (stack.back()->rname == m) {
            stack.pop_back();
        }
        else {
            NDLogger::cerr() << method << "POP_FAIL mismatch rname("
                << data_lay_cache.get_render_name(m) << ")" << std::endl;
        }
    }

    bool push_font(WidgetPtr w, CacheSpecifier cs_font_name, 
                                        CacheSpecifier cs_font_size) {
        // const static char* method = "NDContext::push_font: ";

        // get size if specified, otherwise default to 0
        int font_size_base = 0;
        cspec_int(cs_font_size, w->cspec_int, &font_size_base);

        // defaults so resolution failure doesn't stop us pushing
        ImFont* font = font_map[Static::default_cs];
        const char* font_name = cspec_string(cs_font_name, w->cspec_str, Static::default_cs);
        if (font_name != nullptr) {
            auto font_it = font_map.find(font_name);
            if (font_it != font_map.end())
                font = font_it->second;
        }

        ImGui::PushFont(font, (float)font_size_base);
        font_push_count++;
        return true;
    }

    void pop_font() {
        ImGui::PopFont();
        font_pop_count++;
    }
};

