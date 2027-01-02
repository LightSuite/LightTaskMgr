#pragma once

#include <cstdint>
#include <vector>

#include "process_model.h"

// Pure process parent->child forest built from ppid links in one snapshot.
// Win32-free; the UI owns filtering/expansion and paints the pre-order rows.
namespace core {

struct TreeRow {
    int node = -1;   // index into ProcessTree::nodes
    int depth = 0;   // display indentation depth (kept ancestors only)
};

struct TreeNode {
    uint32_t pid = 0;
    uint32_t ppid = 0;
    int process_index = -1; // index into Snapshot::processes
    int parent = -1;        // node index, -1 = root
    std::vector<int> children;
    int depth = 0;          // structural depth
    int subtree_count = 1;  // self + all descendants
    bool keep = false;      // matches filter or has a matching descendant
    bool has_children = false;
    Agg aggregate;          // self + all descendants (CPU/Mem/Disk/Net/GPU/CPU time/peak max)
    uint32_t status_flags = 0;
    bool net_known = false;
};

struct ProcessTree {
    std::vector<TreeNode> nodes; // parallel to Snapshot::processes
    std::vector<TreeRow> rows;   // pre-order rows (kept nodes only)
};

// Builds the forest and pre-order rows once per snapshot. `matches` is parallel
// to snap.processes (empty = everything matches). Matching nodes and all of
// their ancestors are kept in `rows`; aggregates always include every child.
void build_process_tree(const Snapshot& snap, const std::vector<bool>& matches, ProcessTree& out);

// Rebuilds only the pre-order rows from nodes/keep (e.g. after expansion changes).
void rebuild_tree_rows(ProcessTree& tree);

// Sorts sibling groups (and roots) by the table sort key; keeps rows in sync.
void sort_process_tree(ProcessTree& tree, const Snapshot& snap, ProcessSortKey key, bool desc);

// Number of processes in the subtree rooted at `root_pid` (root included,
// cycle-safe). Used by the "End process tree" confirmation.
int process_tree_count(const Snapshot& snap, uint32_t root_pid);

} // namespace core
