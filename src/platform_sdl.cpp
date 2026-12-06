// Platform layer (SDL3): window, Vulkan surface, input mapping, main loop. Everything OS-specific lives here.

static const char* USAGE =
    "usage: vr [terrain.vrh] [options]\n"
    "  --cam E N ALT YAW PITCH   start camera (EPSG coordinates, altitude m, degrees; 'P' prints the current one)\n"
    "  --size WxH                window size (default 1920x1080)\n"
    "  --frames N                exit after N frames and print average timings\n"
    "  --shot FILE.ppm           save the last frame (with --frames)\n"
    "  --novsync                 present without vsync (for timing)\n"
    "  --hidpi                   render at native pixel density (Retina / scaled displays; default: 1 pixel per point)\n"
    "  --validation              enable the Vulkan validation layer\n"
    "  --debug N                 start in view mode N (0 shaded, 1 LOD, 2 contours, 3 normals); --wire, --coverwire: wireframe\n"
    "  --stance N                start walking: 0 standing, 1 crouching, 2 prone (camera altitude from the ground)\n"
    "  --notrees, --nocover      start with trees / ground cover off (A/B timing);\n"
    "                            --notaa: no temporal anti-aliasing; --noshadows: no sun shadows\n"
    "  --cover FILE              cooked ground cover (default data/cooked/ground_cover.vgc, see cook_ground_cover)\n"
    "  --gallery MODE            start in the plant gallery, view MODE 1-8; --galleryrep R (0-4), --galleryrows N, --galleryrow N,\n"
    "                            --gallerylayout L (0 grid, 1 levels, 2 blend), --gallerydist M (blend distance)\n"
    "  --treedist M              tree draw distance in m (default 3000); --coverdist F: ground-cover distance factor (default 1)\n"
    "  --coversplats             grass as Gaussian splats (M toggles); --export-grass FILE.splats: write the grass model;\n"
    "                            --noocclusion, --backtofront: A/B timing of the grass occlusion test and leaf order\n"
    "\n"
    "controls: click = capture mouse, Esc = release (again = quit), WASD move, Q/E down/up (Space = up),\n"
    "  Shift x8, Ctrl x1/8, wheel = speed, camera presets Z lying, X standing, F free (G toggles), C crouch, 1-4 shaded/LOD/contours/normals, L wireframe,\n"
    "  [ ] finer/coarser terrain LOD, T trees, B ground cover, N ground-cover wireframe, - = tree distance, , . ground-cover distance, J TAA, O shadows, V vsync, F12 or K screenshot,\n"
    "  P print camera, H overlay (FPS graph, keys)\n";

static ViewerCommand map_key(SDL_Scancode sc)
{
    switch (sc) {
    case SDL_SCANCODE_G: return CMD_TOGGLE_WALK;
    case SDL_SCANCODE_1: return CMD_DEBUG_SHADED;
    case SDL_SCANCODE_2: return CMD_DEBUG_LOD;
    case SDL_SCANCODE_3: return CMD_DEBUG_CONTOUR;
    case SDL_SCANCODE_4: return CMD_DEBUG_NORMALS;
    case SDL_SCANCODE_L: return CMD_TOGGLE_WIREFRAME;
    case SDL_SCANCODE_LEFTBRACKET: return CMD_LOD_FINER;
    case SDL_SCANCODE_RIGHTBRACKET: return CMD_LOD_COARSER;
    case SDL_SCANCODE_V: return CMD_TOGGLE_VSYNC;
    case SDL_SCANCODE_F12: return CMD_SCREENSHOT;
    case SDL_SCANCODE_K: return CMD_SCREENSHOT;    // laptops: F12 needs fn (macOS)
    case SDL_SCANCODE_P: return CMD_PRINT_CAMERA;
    case SDL_SCANCODE_T: return CMD_TOGGLE_TREES;
    case SDL_SCANCODE_B: return CMD_TOGGLE_COVER;
    case SDL_SCANCODE_5: return CMD_KEY_5;
    case SDL_SCANCODE_6: return CMD_KEY_6;
    case SDL_SCANCODE_7: return CMD_KEY_7;
    case SDL_SCANCODE_8: return CMD_KEY_8;
    case SDL_SCANCODE_F2: return CMD_GALLERY;
    case SDL_SCANCODE_PAGEUP: return CMD_GALLERY_ROWS_LESS;
    case SDL_SCANCODE_PAGEDOWN: return CMD_GALLERY_ROWS_MORE;
    case SDL_SCANCODE_UP: return CMD_GALLERY_UP;
    case SDL_SCANCODE_DOWN: return CMD_GALLERY_DOWN;
    case SDL_SCANCODE_HOME: return CMD_GALLERY_HOME;
    case SDL_SCANCODE_END: return CMD_GALLERY_END;
    case SDL_SCANCODE_SPACE: return CMD_GALLERY_PAUSE;
    case SDL_SCANCODE_LEFT: return CMD_GALLERY_LEFT;
    case SDL_SCANCODE_RIGHT: return CMD_GALLERY_RIGHT;
    case SDL_SCANCODE_R: return CMD_GALLERY_REP;
    case SDL_SCANCODE_TAB: return CMD_GALLERY_LAYOUT;
    case SDL_SCANCODE_N: return CMD_TOGGLE_COVER_WIRE;
    case SDL_SCANCODE_J: return CMD_TOGGLE_TAA;
    case SDL_SCANCODE_O: return CMD_TOGGLE_SHADOWS;
    case SDL_SCANCODE_MINUS: return CMD_TREE_DIST_LESS;
    case SDL_SCANCODE_EQUALS: return CMD_TREE_DIST_MORE;
    case SDL_SCANCODE_H: return CMD_TOGGLE_OVERLAY;
    case SDL_SCANCODE_Z: return CMD_CAM_LYING;
    case SDL_SCANCODE_X: return CMD_CAM_STANDING;
    case SDL_SCANCODE_F: return CMD_CAM_FREE;
    case SDL_SCANCODE_C: return CMD_STANCE_CROUCH;
    case SDL_SCANCODE_COMMA: return CMD_COVER_DIST_LESS;
    case SDL_SCANCODE_PERIOD: return CMD_COVER_DIST_MORE;
    case SDL_SCANCODE_M: return CMD_TOGGLE_GRASS_SPLATS;
    default: return CMD_NONE;
    }
}

int main(int argc, char** argv)
{
    const char* terrain_path = "data/cooked/terrain.vrh";
    const char* cover_path = "data/cooked/ground_cover.vgc";
    u32 width = 1920, height = 1080, max_frames = 0;
    const char* shot_path = NULL;
    bool validation = false, vsync = true, have_cam = false, wire = false, cover_wire = false, hidpi = false, trees = true, cover = true, taa = true, shadows = true;
    u32 debug_mode = 0;
    i32 stance = -1;
    i32 gallery_mode = 0, gallery_rep = 0, gallery_rows = 3, gallery_row = 0, gallery_layout = 0;
    f32 gallery_dist = 3.0f;
    f32 tree_dist = 3000.0f, cover_dist = 1.0f;
    bool cover_splats = false, grass_occlusion = true, grass_back_to_front = false;
    const char* grass_export = NULL;
    f64 cam_args[5] = {};
#ifdef VR_DEBUG
    validation = true;
#endif
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--cam") && i + 5 < argc) { for (int k = 0; k < 5; k++) cam_args[k] = atof(argv[++i]); have_cam = true; }
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) { if (sscanf(argv[++i], "%ux%u", &width, &height) != 2) FATAL("--size WxH"); }
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) max_frames = (u32)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot_path = argv[++i];
        else if (!strcmp(argv[i], "--novsync")) vsync = false;
        else if (!strcmp(argv[i], "--hidpi")) hidpi = true;
        else if (!strcmp(argv[i], "--validation")) validation = true;
        else if (!strcmp(argv[i], "--debug") && i + 1 < argc) debug_mode = (u32)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--wire")) wire = true;
        else if (!strcmp(argv[i], "--coverwire")) cover_wire = true;
        else if (!strcmp(argv[i], "--gallery") && i + 1 < argc) { int m = atoi(argv[++i]); gallery_mode = CLAMP(m, 1, 8); }
        else if (!strcmp(argv[i], "--galleryrep") && i + 1 < argc) { int r = atoi(argv[++i]); gallery_rep = CLAMP(r, 0, 4); }
        else if (!strcmp(argv[i], "--galleryrows") && i + 1 < argc) { int r = atoi(argv[++i]); gallery_rows = CLAMP(r, 1, 6); }
        else if (!strcmp(argv[i], "--galleryrow") && i + 1 < argc) gallery_row = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--gallerylayout") && i + 1 < argc) { int l = atoi(argv[++i]); gallery_layout = CLAMP(l, 0, 2); }
        else if (!strcmp(argv[i], "--gallerydist") && i + 1 < argc) gallery_dist = (f32)atof(argv[++i]);
        else if (!strcmp(argv[i], "--notrees")) trees = false;
        else if (!strcmp(argv[i], "--nocover")) cover = false;
        else if (!strcmp(argv[i], "--notaa")) taa = false;
        else if (!strcmp(argv[i], "--noshadows")) shadows = false;
        else if (!strcmp(argv[i], "--stance") && i + 1 < argc) { int s = atoi(argv[++i]); stance = CLAMP(s, 0, 2); }
        else if (!strcmp(argv[i], "--cover") && i + 1 < argc) cover_path = argv[++i];
        else if (!strcmp(argv[i], "--coverdist") && i + 1 < argc) cover_dist = CLAMP((f32)atof(argv[i + 1]), 0.5f, 8.0f), i++;
        else if (!strcmp(argv[i], "--treedist") && i + 1 < argc) tree_dist = (f32)atof(argv[++i]);
        else if (!strcmp(argv[i], "--coversplats")) cover_splats = true;
        else if (!strcmp(argv[i], "--noocclusion")) grass_occlusion = false;
        else if (!strcmp(argv[i], "--backtofront")) grass_back_to_front = true;
        else if (!strcmp(argv[i], "--export-grass") && i + 1 < argc) grass_export = argv[++i];
        else if (argv[i][0] == '-') { fputs(USAGE, stderr); return 1; }
        else terrain_path = argv[i];
    }

    static Viewer v;   // large; keep off the stack
    terrain_load(&v.terrain, terrain_path);

    if (!SDL_Init(SDL_INIT_VIDEO)) FATAL("SDL_Init: %s", SDL_GetError());

    // One Vulkan loader for SDL and us (vk_functions.cpp). SDL's default search covers Linux, Windows and a
    // system-wide macOS SDK install; the fallbacks cover a non-global macOS SDK and Homebrew.
    bool vulkan_loaded = SDL_Vulkan_LoadLibrary(NULL);
#ifdef __APPLE__
    char sdk_path[1024];
    const char* fallbacks[] = {sdk_path, "/usr/local/lib/libvulkan.1.dylib", "/opt/homebrew/lib/libvulkan.1.dylib"};
    snprintf(sdk_path, sizeof(sdk_path), "%s/lib/libvulkan.1.dylib", getenv("VULKAN_SDK") ? getenv("VULKAN_SDK") : ".");
    for (u32 i = 0; i < ARRAY_COUNT(fallbacks) && !vulkan_loaded; i++) vulkan_loaded = SDL_Vulkan_LoadLibrary(fallbacks[i]);
#endif
    if (!vulkan_loaded) FATAL("cannot load the Vulkan loader: %s", SDL_GetError());
    vk_load_global((PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr());

    SDL_Window* window = SDL_CreateWindow("vegetation-renderer", (int)width, (int)height,
                                          SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | (hidpi ? SDL_WINDOW_HIGH_PIXEL_DENSITY : 0));
    if (!window) FATAL("SDL_CreateWindow: %s", SDL_GetError());
    Uint32 ext_count = 0;
    const char* const* exts = SDL_Vulkan_GetInstanceExtensions(&ext_count);
    if (!exts) FATAL("SDL_Vulkan_GetInstanceExtensions: %s", SDL_GetError());
    vk_create_instance(&v.vk, exts, ext_count, validation);
    VkSurfaceKHR surface;
    if (!SDL_Vulkan_CreateSurface(window, v.vk.instance, NULL, &surface)) FATAL("SDL_Vulkan_CreateSurface: %s", SDL_GetError());
    vk_init_device(&v.vk, surface);
    v.vk.vsync = vsync;
    int pw, ph;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    if (!vk_create_swapchain(&v.vk, (u32)pw, (u32)ph)) FATAL("window has zero size");

    char shader_path[1024];
    snprintf(shader_path, sizeof(shader_path), "%sshaders/terrain.spv", SDL_GetBasePath());
    terrain_upload(&v.terrain, &v.vk);
    terrain_create_pipelines(&v.terrain, &v.vk, shader_path);
    snprintf(shader_path, sizeof(shader_path), "%sshaders/", SDL_GetBasePath());
    veg_init(&v.veg, &v.terrain, &v.vk, shader_path);
    gc_init(&v.cover, &v.vk, cover_path, shader_path);
    gs_init(&v.grass, &v.vk, shader_path, grass_export);
    viewer_init_post(&v, shader_path);
    shadows_init(&v.shadows, &v.vk, shader_path);
    gallery_init(&v.gallery, &v.vk, &v.cover, &v.veg, shader_path);
    v.gallery.rows = (u32)gallery_rows;
    v.gallery.rep = (u32)gallery_rep;
    v.show_shadows = shadows;
    v.taa = taa;
    overlay_init(&v.overlay, &v.vk, shader_path);
    v.gallery.row = gallery_row;
    v.gallery.layout = (u32)gallery_layout;
    v.gallery.blend_dist = CLAMP(gallery_dist, 0.5f, 200.0f);
    if (gallery_mode) { v.gallery.mode = (u32)gallery_mode; gallery_toggle(&v); }
    v.show_trees = trees;
    v.show_cover = cover;
    v.cover_wire = cover_wire && v.cover.wire;
    v.cover_dist = cover_dist;
    v.grass_splats = cover_splats && v.grass.enabled;
    v.grass.occlusion = grass_occlusion;
    v.grass.back_to_front = grass_back_to_front;
    v.tree_dist = tree_dist;

    // Camera: --cam; else standing at the reference forest edge (meadow in front of a mixed stand, Grafenwoehr DGM1)
    // if the terrain contains it; else 60 m above the centre of the terrain looking north.
    const TerrainFileHeader* th = &v.terrain.hdr;
    Camera* cam = &v.cam;
    cam->speed = 15.0f;
    const f64 EDGE_E = 709030.0, EDGE_N = 5511060.0, EDGE_YAW = 300.0, EDGE_PITCH = -4.0;
    bool edge = !have_cam && EDGE_E > th->origin_e && EDGE_E < th->origin_e + (th->width - 1) * th->spacing &&
                EDGE_N > th->origin_n && EDGE_N < th->origin_n + (th->height - 1) * th->spacing;
    if (edge) {
        have_cam = true;
        cam_args[0] = EDGE_E; cam_args[1] = EDGE_N; cam_args[3] = EDGE_YAW; cam_args[4] = EDGE_PITCH;
        if (stance < 0) stance = STANCE_STAND;
    }
    if (have_cam) {
        cam->pos[0] = cam_args[0] - th->origin_e;
        cam->pos[2] = cam_args[1] - th->origin_n;
        cam->pos[1] = cam_args[2];
        cam->yaw = (f32)(cam_args[3] * 3.14159265 / 180.0);
        cam->pitch = (f32)(cam_args[4] * 3.14159265 / 180.0);
    } else {
        cam->pos[0] = 0.5 * (th->width - 1) * th->spacing;
        cam->pos[2] = 0.5 * (th->height - 1) * th->spacing;
        cam->pos[1] = terrain_height(&v.terrain, cam->pos[0], cam->pos[2]) + 60.0;
        cam->pitch = -0.15f;
    }
    if (stance >= 0) {
        cam->walk = true;
        cam->stance = (u32)stance;
        cam->eye = STANCE_EYE[stance];
        cam->speed = STANCE_SPEED[stance];
        cam->pos[1] = terrain_height(&v.terrain, cam->pos[0], cam->pos[2]) + cam->eye;
    }
    v.target_px = 6.0f;
    v.debug_mode = debug_mode;
    v.wireframe = wire && v.terrain.pipeline_wire;
    fputs(USAGE + strlen("usage: vr [terrain.vrh] [options]\n"), stdout);

    bool captured = false, running = true;
    u64 freq = SDL_GetPerformanceFrequency(), last = SDL_GetPerformanceCounter(), title_time = last;
    u32 frames = 0, title_frames = 0;
    f64 sum_cpu_ms = 0, sum_gpu_ms = 0, title_cpu_ms = 0, sum_pass_ms[GPU_PASSES] = {};
    while (running) {
        ViewerInput in = {};
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_EVENT_QUIT: running = false; break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: v.swapchain_dirty = true; break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (!captured) { captured = true; SDL_SetWindowRelativeMouseMode(window, true); }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (captured) { in.mouse_dx += e.motion.xrel; in.mouse_dy += e.motion.yrel; }
                break;
            case SDL_EVENT_MOUSE_WHEEL: in.wheel += e.wheel.y; break;
            case SDL_EVENT_KEY_DOWN:
                if (e.key.repeat) break;
                if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
                    if (captured) { captured = false; SDL_SetWindowRelativeMouseMode(window, false); }
                    else running = false;
                    break;
                }
                if (ViewerCommand c = map_key(e.key.scancode); c != CMD_NONE && in.command_count < ARRAY_COUNT(in.commands))
                    in.commands[in.command_count++] = c;
                break;
            }
        }
        // Scancodes: physical positions, so WASD works on QWERTZ/AZERTY layouts too.
        const bool* k = SDL_GetKeyboardState(NULL);
        in.forward = k[SDL_SCANCODE_W];
        in.back = k[SDL_SCANCODE_S];
        in.left = k[SDL_SCANCODE_A];
        in.right = k[SDL_SCANCODE_D];
        in.up = k[SDL_SCANCODE_E] || k[SDL_SCANCODE_SPACE];
        in.down = k[SDL_SCANCODE_Q];
        in.fast = k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT];
        in.slow = k[SDL_SCANCODE_LCTRL] || k[SDL_SCANCODE_RCTRL];
        if (max_frames) in = {};    // --frames runs are benchmarks: deterministic camera, no input

        u64 now = SDL_GetPerformanceCounter();
        f32 dt = MIN((f32)((f64)(now - last) / freq), 0.1f);
        f64 frame_ms = (f64)(now - last) * 1000.0 / freq;
        last = now;
        overlay_frame(&v.overlay, (f32)(frame_ms * 0.001));
        viewer_update(&v, &in, dt);

        if (max_frames && frames + 1 == max_frames && shot_path) v.screenshot_path = shot_path;
        if (v.swapchain_dirty) {
            SDL_GetWindowSizeInPixels(window, &pw, &ph);
            if (!vk_create_swapchain(&v.vk, (u32)pw, (u32)ph)) { SDL_Delay(16); continue; }   // minimized
            v.swapchain_dirty = false;
        }
        if (!viewer_render(&v)) v.swapchain_dirty = true;

        frames++;
        if (frames > 1) {
            sum_cpu_ms += frame_ms;
            sum_gpu_ms += v.gpu_ms;
            for (u32 i = 0; i < GPU_PASSES; i++) sum_pass_ms[i] += v.gpu_pass_ms[i];
        }
        title_frames++;
        title_cpu_ms += frame_ms;
        if ((f64)(now - title_time) / freq > 0.25) {
            const Camera* c = &v.cam;
            char title[384];
            snprintf(title, sizeof(title), "vr %ux%u | %.2f ms, gpu %.2f (shadow %.2f terrain %.2f trees %.2f cover %.2f + %.2f post %.2f) | %u trees in %u chunks, dist %.0f m | "
                     "E %.0f N %.0f alt %.1f (+%.1f) | %.1f m/s %s%s",
                     v.vk.extent.width, v.vk.extent.height, title_cpu_ms / title_frames, v.gpu_ms, v.gpu_pass_ms[0], v.gpu_pass_ms[1], v.gpu_pass_ms[2], v.gpu_pass_ms[3], v.gpu_pass_ms[4], v.gpu_pass_ms[5],
                     v.veg.tree_candidates, v.veg.chunk_count, v.tree_dist,
                     th->origin_e + c->pos[0], th->origin_n + c->pos[2], c->pos[1], c->pos[1] - terrain_height(&v.terrain, c->pos[0], c->pos[2]),
                     c->speed, c->walk ? (c->stance == STANCE_PRONE ? "prone" : c->stance == STANCE_CROUCH ? "crouch" : "walk") : "fly", captured ? "" : " | click to look");
            SDL_SetWindowTitle(window, title);
            title_time = now;
            title_frames = 0;
            title_cpu_ms = 0;
        }
        if (max_frames && frames >= max_frames) running = false;
    }
    vkDeviceWaitIdle(v.vk.device);
    if (max_frames) viewer_print_camera(&v);
    if (frames > 1)
        printf("%u frames at %ux%u: avg %.2f ms frame, %.2f ms gpu (shadow %.2f, terrain %.2f, trees %.2f, cover %.2f + %s %.2f, post %.2f), %u patches, %u tree candidates\n",
               frames, v.vk.extent.width, v.vk.extent.height, sum_cpu_ms / (frames - 1), sum_gpu_ms / (frames - 1),
               sum_pass_ms[0] / (frames - 1), sum_pass_ms[1] / (frames - 1), sum_pass_ms[2] / (frames - 1), sum_pass_ms[3] / (frames - 1), v.grass_splats ? "grass splats" : "impostors", sum_pass_ms[4] / (frames - 1), sum_pass_ms[5] / (frames - 1), v.node_count, v.veg.tree_candidates);
    if (v.grass_splats && frames > 1) {
        const GsStats* s = &v.grass.last;
        printf("grass splats (last frame): %u leaves (%u far), tufts per level %u/%u/%u/%u, %u tuft splats, %u far splats, %u leaves occluded\n", v.grass.leaf_count,
               v.grass.leaf_far, s->tufts[0], s->tufts[1], s->tufts[2], s->tufts[3], s->splats, s->far_splats, s->occluded);
    }
    // Process exit releases the rest (no per-object teardown; docs/02 lifetime rules).
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
