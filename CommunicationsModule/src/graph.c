#include <stdbool.h>
#include <float.h>
#include <stddef.h>
#include "graph.h"

static dir_t opposite(dir_t d)
{
    return (dir_t)((d + 2) % 4);   // N<->S, E<->W
}

static bool valid_node(const graph_t *g, int i)
{
    return i >= 0 && i < g->num_nodes;
}

int graph_add_edge(graph_t *g, int a, int b, float length, dir_t dir_leave, dir_t dir_arrive)
{
    if (!valid_node(g, a) || !valid_node(g, b) || a == b)
        return -1;

    node_t *na = &g->nodes[a], *nb = &g->nodes[b];
    if (na->num_edges >= MAX_EDGES_PER_NODE || nb->num_edges >= MAX_EDGES_PER_NODE)
        return -1;

    na->edges[na->num_edges++] = (edge_t){ .to = b, .length = length,
                                           .leaves_as = dir_leave, .arrives_as = dir_arrive };
    // The other way: leave b opposite to how you arrived, arrive at a opposite to how you left
    nb->edges[nb->num_edges++] = (edge_t){ .to = a, .length = length,
                                           .leaves_as = opposite(dir_arrive),
                                           .arrives_as = opposite(dir_leave) };
    return 0;
}

const edge_t *find_edge(const graph_t *g, int a, int b)
{
    if (!valid_node(g, a))
        return NULL;
    const node_t *n = &g->nodes[a];
    for (int e = 0; e < n->num_edges; e++)
        if (n->edges[e].to == b)
            return &n->edges[e];
    return NULL;
}

int node_from_name(const graph_t *g, const char *name)
{
    if (name[0] == '\0' || name[1] != '\0')    // exactly one letter
        return NO_NODE;
    for (int i = 0; i < g->num_nodes; i++)
        if (g->nodes[i].name == name[0])
            return i;
    return NO_NODE;
}

int construct_graph(graph_t *g)
{
    // The track as drawn in the GUI (Gui/index.html). x grows east, y grows south.
    // Working assumption until the real track is finished: change this function,
    // the GUI and PICKUPS in tests/test_graph.c together when the track changes.
    //
    //   A ---- B ---- C      A, C, G, I: corners, marked so the camera sees them
    //   |             |      B: pickup on the straight road
    //   D ---- E ---- F      D, E, F, H: T-junctions (also pickups)
    //   |      |      |
    //   G ---- H ---- I
    //
    // Every node must be visible to the camera (stop line or junction), otherwise the
    // car's node counting goes out of sync (audit #32).
    static const char names[] = "ABCDEFGHI";       // one name per node, in index order
    enum { A, B, C, D, E, F, G, H, I };

    // TODO (measure on the track): segment lengths in cm. For now proportional
    // to the GUI drawing (170 px across, 110 px down).
    const float ACROSS = 170.0f;
    const float DOWN   = 110.0f;

    *g = (graph_t){ .num_nodes = 9 };              // start from an empty graph
    for (int i = 0; i < g->num_nodes; i++) {
        g->nodes[i].id   = i;
        g->nodes[i].name = names[i];
        g->nodes[i].type = NODE_STOPLINE;          // corners A, C, G, I
    }
    g->nodes[B].type = NODE_PICKUP;
    g->nodes[D].type = g->nodes[E].type = g->nodes[F].type = g->nodes[H].type = NODE_INTERSECTION;

    int err = 0;                                   // all roads are straight: same direction twice
    err |= graph_add_edge(g, A, B, ACROSS, DIR_EAST,  DIR_EAST);
    err |= graph_add_edge(g, B, C, ACROSS, DIR_EAST,  DIR_EAST);
    err |= graph_add_edge(g, D, E, ACROSS, DIR_EAST,  DIR_EAST);
    err |= graph_add_edge(g, E, F, ACROSS, DIR_EAST,  DIR_EAST);
    err |= graph_add_edge(g, G, H, ACROSS, DIR_EAST,  DIR_EAST);
    err |= graph_add_edge(g, H, I, ACROSS, DIR_EAST,  DIR_EAST);
    err |= graph_add_edge(g, A, D, DOWN,   DIR_SOUTH, DIR_SOUTH);
    err |= graph_add_edge(g, C, F, DOWN,   DIR_SOUTH, DIR_SOUTH);
    err |= graph_add_edge(g, D, G, DOWN,   DIR_SOUTH, DIR_SOUTH);
    err |= graph_add_edge(g, E, H, DOWN,   DIR_SOUTH, DIR_SOUTH);
    err |= graph_add_edge(g, F, I, DOWN,   DIR_SOUTH, DIR_SOUTH);
    return err ? -1 : 0;
}

int shortest_path_no_uturn(const graph_t *g, int start_prev, int start,
                           int goal, int goal_prev, int route[MAX_ROUTE])
{
    static float dist[MAX_NODES][MAX_NODES];     // dist[prev][node]
    static int   back[MAX_NODES][MAX_NODES];     // previous state's prev
    static bool  done[MAX_NODES][MAX_NODES];
    int n = g->num_nodes;

    if (!valid_node(g, start_prev) || !valid_node(g, start) || !valid_node(g, goal))
        return -1;

    for (int p = 0; p < n; p++)
        for (int u = 0; u < n; u++) {
            dist[p][u] = FLT_MAX;
            back[p][u] = NO_NODE;
            done[p][u] = false;
        }
    dist[start_prev][start] = 0;

    int end_p = NO_NODE, end_u = NO_NODE;

    for (;;) {
        int bp = -1, bu = -1;                    // closest unfinished state
        for (int p = 0; p < n; p++)
            for (int u = 0; u < n; u++)
                if (!done[p][u] && dist[p][u] < FLT_MAX &&
                    (bp < 0 || dist[p][u] < dist[bp][bu])) { bp = p; bu = u; }
        if (bp < 0) break;                       // nothing left: unreachable
        done[bp][bu] = true;

        if (bu == goal && (goal_prev == NO_NODE || bp == goal_prev)) {
            end_p = bp; end_u = bu;
            break;
        }

        // Which way is the car facing when it stands at bu? (NULL if start_prev
        // is not a neighbour of start: then only the same-node rule applies)
        const edge_t *in = find_edge(g, bp, bu);

        const node_t *node = &g->nodes[bu];
        for (int e = 0; e < node->num_edges; e++) {
            int v = node->edges[e].to;
            if (v == bp)                         // back to the same node
                continue;
            if (in && (node->edges[e].leaves_as - in->arrives_as + 4) % 4 == 2)
                continue;                        // heading reverses: not allowed
            float nd = dist[bp][bu] + node->edges[e].length;
            if (nd < dist[bu][v]) {
                dist[bu][v] = nd;
                back[bu][v] = bp;
            }
        }
    }
    if (end_u == NO_NODE) return -1;

    int tmp[MAX_ROUTE], k = 0;                   // walk back through the states
    int p = end_p, u = end_u;
    while (!(p == start_prev && u == start)) {
        tmp[k++] = u;
        int pp = back[p][u];
        u = p;
        p = pp;
    }
    tmp[k++] = start;
    for (int i = 0; i < k; i++)                  // reverse: start .. goal
        route[i] = tmp[k - 1 - i];
    return k;
}