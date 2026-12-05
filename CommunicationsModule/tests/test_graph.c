#include "unity.h"
#include "graph.h"
#include <stdbool.h>
#include <stdio.h>

static graph_t g;
static int route[MAX_ROUTE];

/* The pickups in Gui/script.js: the node, and the node the car must arrive from
 * (so the car stops on the right side of the road) */
static const char PICKUPS[][2] = { {'B','C'}, {'D','A'}, {'E','F'}, {'F','I'}, {'H','G'} };
#define NUM_PICKUPS ((int)(sizeof PICKUPS / sizeof PICKUPS[0]))

static int node(char name)
{
    char s[2] = { name, '\0' };
    return node_from_name(&g, s);
}

/* True if the car can drive r[0..n-1], having arrived at r[0] from prev:
 * every step is a road and the car never turns back. */
static bool drivable(int prev, const int *r, int n)
{
    int last = prev;
    for (int i = 0; i + 1 < n; i++) {
        const edge_t *in  = find_edge(&g, last, r[i]);
        const edge_t *out = find_edge(&g, r[i], r[i + 1]);
        if (!in || !out || r[i + 1] == last)
            return false;
        if ((out->leaves_as - in->arrives_as + 4) % 4 == 2)   // heading reverses
            return false;
        last = r[i];
    }
    return true;
}

void setUp(void)
{
    TEST_ASSERT_EQUAL_INT(0, construct_graph(&g));
}

void tearDown(void)
{
}

void test_map_has_the_nine_gui_nodes(void)
{
    TEST_ASSERT_EQUAL_INT(9, g.num_nodes);
    for (char c = 'A'; c <= 'I'; c++)
        TEST_ASSERT_TRUE(node(c) != NO_NODE);
}

void test_unknown_names_are_rejected(void)
{
    TEST_ASSERT_EQUAL_INT(NO_NODE, node_from_name(&g, "J"));
    TEST_ASSERT_EQUAL_INT(NO_NODE, node_from_name(&g, ""));
    TEST_ASSERT_EQUAL_INT(NO_NODE, node_from_name(&g, "AB"));
}

void test_roads_match_the_gui(void)
{
    static const char *ROADS[] = { "AB", "BC", "AD", "CF", "DE", "EF",
                                   "DG", "EH", "FI", "GH", "HI" };
    for (int i = 0; i < (int)(sizeof ROADS / sizeof ROADS[0]); i++) {
        TEST_ASSERT_NOT_NULL(find_edge(&g, node(ROADS[i][0]), node(ROADS[i][1])));
        TEST_ASSERT_NOT_NULL(find_edge(&g, node(ROADS[i][1]), node(ROADS[i][0])));
    }
    TEST_ASSERT_NULL(find_edge(&g, node('B'), node('E')));   // no road B-E in the GUI
}

void test_every_pickup_direction_is_a_road(void)
{
    for (int i = 0; i < NUM_PICKUPS; i++)
        TEST_ASSERT_NOT_NULL(find_edge(&g, node(PICKUPS[i][1]), node(PICKUPS[i][0])));
}

void test_already_at_goal_from_the_right_side_gives_one_node(void)
{
    // #12 relies on this: a leg of one node means "already there"
    int n = shortest_path_no_uturn(&g, node('C'), node('B'), node('B'), node('C'), route);
    TEST_ASSERT_EQUAL_INT(1, n);
    TEST_ASSERT_EQUAL_INT(node('B'), route[0]);
}

void test_no_u_turn_at_the_start(void)
{
    // At B facing east (came from A). A is right behind, so the car must go round.
    int n = shortest_path_no_uturn(&g, node('A'), node('B'), node('A'), NO_NODE, route);
    TEST_ASSERT_TRUE(n > 2);
    TEST_ASSERT_TRUE(route[1] != node('A'));
    TEST_ASSERT_TRUE(drivable(node('A'), route, n));
}

void test_route_from_the_start_position_to_every_pickup(void)
{
    // GUI: "Place robot HERE" at B, "Direction ->", so the car came from A
    char msg[32];
    for (int i = 0; i < NUM_PICKUPS; i++) {
        int pick = node(PICKUPS[i][0]), from = node(PICKUPS[i][1]);
        int n = shortest_path_no_uturn(&g, node('A'), node('B'), pick, from, route);
        snprintf(msg, sizeof msg, "start -> pickup %c", PICKUPS[i][0]);
        TEST_ASSERT_TRUE_MESSAGE(n >= 2, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(pick, route[n - 1], msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(from, route[n - 2], msg);   // arrives from the right side
        TEST_ASSERT_TRUE_MESSAGE(drivable(node('A'), route, n), msg);
    }
}

void test_route_between_every_pair_of_pickups(void)
{
    // Leg 2 of a mission: the car stands at a pickup (arrived from its "previous")
    // and drives to any other pickup, arriving from that one's "previous".
    char msg[32];
    for (int i = 0; i < NUM_PICKUPS; i++) {
        for (int j = 0; j < NUM_PICKUPS; j++) {
            if (i == j)
                continue;
            int pick = node(PICKUPS[i][0]), pick_from = node(PICKUPS[i][1]);
            int drop = node(PICKUPS[j][0]), drop_from = node(PICKUPS[j][1]);
            int n = shortest_path_no_uturn(&g, pick_from, pick, drop, drop_from, route);
            snprintf(msg, sizeof msg, "pickup %c -> drop-off %c", PICKUPS[i][0], PICKUPS[j][0]);
            TEST_ASSERT_TRUE_MESSAGE(n >= 2, msg);
            TEST_ASSERT_EQUAL_INT_MESSAGE(drop, route[n - 1], msg);
            TEST_ASSERT_EQUAL_INT_MESSAGE(drop_from, route[n - 2], msg);
            TEST_ASSERT_TRUE_MESSAGE(drivable(pick_from, route, n), msg);
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_map_has_the_nine_gui_nodes);
    RUN_TEST(test_unknown_names_are_rejected);
    RUN_TEST(test_roads_match_the_gui);
    RUN_TEST(test_every_pickup_direction_is_a_road);
    RUN_TEST(test_already_at_goal_from_the_right_side_gives_one_node);
    RUN_TEST(test_no_u_turn_at_the_start);
    RUN_TEST(test_route_from_the_start_position_to_every_pickup);
    RUN_TEST(test_route_between_every_pair_of_pickups);
    return UNITY_END();
}