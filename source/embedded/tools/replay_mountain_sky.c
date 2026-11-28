#include "iscreen_scene.h"
extern const iscreen_scene_program_t iscreen_scene_summit_cloud_sea;
extern const iscreen_scene_program_t iscreen_scene_mountain_sunrise;
extern const iscreen_scene_program_t iscreen_scene_floating_islands;
extern const iscreen_scene_program_t iscreen_scene_himalaya_peaks;
extern const iscreen_scene_program_t iscreen_scene_balloon_valley_sunrise;
const iscreen_scene_entry_t iscreen_scenes[] = {
    {&iscreen_scene_summit_cloud_sea, 48000},
    {&iscreen_scene_mountain_sunrise, 40000},
    {&iscreen_scene_floating_islands, 18000},
    {&iscreen_scene_himalaya_peaks, 20000},
    {&iscreen_scene_balloon_valley_sunrise, 46000}};
const size_t iscreen_scene_count = 5;
/* Reuse replay timing and output without changing the production catalogue. */
#define main mountain_sky_replay_main
#include "replay_native_scenes.c"
#undef main
int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--sizes") == 0) {
        for (size_t i = 0; i < iscreen_scene_count; ++i)
            printf("%s %zu\n", iscreen_scenes[i].program->id, iscreen_scenes[i].program->state_bytes);
        return EXIT_SUCCESS;
    }
    return mountain_sky_replay_main(argc, argv);
}
