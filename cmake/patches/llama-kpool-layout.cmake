# SPDX-License-Identifier: AGPL-3.0-only
# Hoist struct llama_memory_hybrid_idx::kpool_layout above the constructor in
# src/llama-memory-hybrid-idx.cpp so Clang 23 + libc++ never instantiates
# std::unique_ptr<kpool_layout>::~unique_ptr() on an incomplete type during
# constructor exception-unwinding checks.

set(target_file "src/llama-memory-hybrid-idx.cpp")
if(NOT EXISTS "${target_file}")
  message(FATAL_ERROR "llama-kpool-layout: missing ${target_file}")
endif()

file(READ "${target_file}" content)

string(FIND "${content}" "struct llama_memory_hybrid_idx::kpool_layout {" struct_pos)
string(FIND "${content}" "llama_memory_hybrid_idx::llama_memory_hybrid_idx(" ctor_pos)

if(struct_pos EQUAL -1 OR ctor_pos EQUAL -1)
  message(STATUS "llama-kpool-layout: pattern not found, skipping")
  return()
endif()

if(struct_pos LESS ctor_pos)
  message(STATUS "llama-kpool-layout: already hoisted")
  return()
endif()

set(struct_block "// Which cells of a sequence make up which pool, for the whole cache.
struct llama_memory_hybrid_idx::kpool_layout {
    struct seq {
        llama_pos pos_min = 0;
        uint32_t  strm    = 0; // Stream holding this sequence's cells
        std::vector<std::pair<llama_pos, uint32_t>> cells; // Position and stream local cell pairs, sorted by position.
        std::vector<uint32_t> pools;

        // Where the pool scan stopped, so an append resumes instead of starting over.
        size_t j_next = 0;
    };

    std::array<seq, LLAMA_MAX_SEQ> seqs;

    uint32_t n_pool_real = 0;
};
")

string(FIND "${content}" "${struct_block}" block_pos)
if(block_pos EQUAL -1)
  message(FATAL_ERROR "llama-kpool-layout: unexpected kpool_layout block formatting in ${target_file}")
endif()

string(REPLACE "${struct_block}" "" content "${content}")
string(REPLACE
  "llama_memory_hybrid_idx::llama_memory_hybrid_idx("
  "${struct_block}\nllama_memory_hybrid_idx::llama_memory_hybrid_idx("
  content "${content}")

file(WRITE "${target_file}" "${content}")
message(STATUS "llama-kpool-layout: hoisted kpool_layout above constructor")
