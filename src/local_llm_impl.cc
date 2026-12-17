// SPDX-License-Identifier: AGPL-3.0-only
// pradio.local_llm implementation bridge: optional embedded llama.cpp backend.

#if defined(PRADIO_HAVE_LLAMA_CPP)

#include <llama.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

extern "C" {

bool pradio_llama_is_compiled_in() {
  return true;
}

int pradio_llama_complete_json(const char* model_path,
                               const char* system_prompt,
                               const char* user_prompt,
                               int n_threads,
                               int n_ctx,
                               int max_tokens,
                               float temperature,
                               char* out_buf,
                               std::size_t out_cap,
                               char* err_buf,
                               std::size_t err_cap) {
  auto set_err = [&](const char* msg) {
    if (err_buf != nullptr && err_cap > 0) {
      std::snprintf(err_buf, err_cap, "%s", msg != nullptr ? msg : "unknown error");
    }
  };
  auto set_out = [&](const std::string& text) {
    if (out_buf != nullptr && out_cap > 0) {
      const std::size_t n = std::min(text.size(), out_cap - 1);
      std::memcpy(out_buf, text.data(), n);
      out_buf[n] = '\0';
    }
  };

  if (model_path == nullptr || model_path[0] == '\0') {
    set_err("model path is empty");
    return -1;
  }
  if (system_prompt == nullptr || user_prompt == nullptr) {
    set_err("prompt is null");
    return -1;
  }

  static std::mutex mu;
  static std::string cached_path;
  static llama_model* cached_model = nullptr;

  std::lock_guard lock(mu);

  if (cached_model == nullptr || cached_path != model_path) {
    if (cached_model != nullptr) {
      llama_model_free(cached_model);
      cached_model = nullptr;
      cached_path.clear();
    }
    llama_backend_init();
    llama_model_params mparams = llama_model_default_params();
    cached_model = llama_model_load_from_file(model_path, mparams);
    if (cached_model == nullptr) {
      llama_backend_free();
      set_err("failed to load GGUF model from local_model_path");
      return -1;
    }
    cached_path = model_path;
  }

  const llama_vocab* vocab = llama_model_get_vocab(cached_model);
  if (vocab == nullptr) {
    set_err("model vocab unavailable");
    return -1;
  }

  llama_context_params cparams = llama_context_default_params();
  cparams.n_ctx = static_cast<std::uint32_t>(std::clamp(n_ctx, 128, 8192));
  cparams.n_threads = static_cast<std::int32_t>(std::clamp(n_threads, 1, 32));
  cparams.n_threads_batch = cparams.n_threads;

  llama_context* ctx = llama_init_from_model(cached_model, cparams);
  if (ctx == nullptr) {
    set_err("failed to create llama context");
    return -1;
  }

  struct ContextGuard {
    llama_context* ptr = nullptr;
    ~ContextGuard() {
      if (ptr != nullptr) {
        llama_free(ptr);
      }
    }
  } ctx_guard{ctx};

  std::string prompt;
  prompt += "<|im_start|>system\n";
  prompt += system_prompt;
  prompt += "<|im_end|>\n<|im_start|>user\n";
  prompt += user_prompt;
  prompt += "<|im_end|>\n<|im_start|>assistant\n";

  const int32_t n_prompt_max = static_cast<int32_t>(prompt.size() + 16);
  std::vector<llama_token> prompt_tokens(static_cast<std::size_t>(n_prompt_max));
  const int32_t n_prompt =
      llama_tokenize(vocab, prompt.data(), static_cast<int32_t>(prompt.size()),
                     prompt_tokens.data(), n_prompt_max, true, false);
  if (n_prompt < 0) {
    set_err("failed to tokenize prompt");
    return -1;
  }
  prompt_tokens.resize(static_cast<std::size_t>(n_prompt));

  if (n_prompt + max_tokens > static_cast<int32_t>(cparams.n_ctx)) {
    const int32_t max_prompt = std::max<int32_t>(16, static_cast<int32_t>(cparams.n_ctx) - max_tokens);
    if (n_prompt > max_prompt) {
      prompt_tokens.resize(static_cast<std::size_t>(max_prompt));
    }
  }

  if (prompt_tokens.empty()) {
    set_err("empty tokenized prompt");
    return -1;
  }

  llama_batch batch = llama_batch_get_one(prompt_tokens.data(),
                                          static_cast<int32_t>(prompt_tokens.size()));
  if (llama_decode(ctx, batch) != 0) {
    set_err("llama_decode failed on prompt");
    return -1;
  }

  llama_sampler_chain_params sparams = llama_sampler_chain_default_params();
  llama_sampler* chain = llama_sampler_chain_init(sparams);
  if (chain == nullptr) {
    set_err("failed to create sampler chain");
    return -1;
  }
  struct SamplerGuard {
    llama_sampler* ptr = nullptr;
    ~SamplerGuard() {
      if (ptr != nullptr) {
        llama_sampler_free(ptr);
      }
    }
  } sampler_guard{chain};

  if (temperature <= 0.0f) {
    llama_sampler_chain_add(chain, llama_sampler_init_greedy());
  } else {
    llama_sampler_chain_add(chain, llama_sampler_init_temp(temperature));
    llama_sampler_chain_add(chain, llama_sampler_init_dist(LLAMA_DEFAULT_SEED));
  }

  std::string output;
  output.reserve(static_cast<std::size_t>(std::clamp(max_tokens, 16, 2048)) * 4u);

  const int32_t limit = std::clamp(max_tokens, 1, 2048);
  for (int32_t step = 0; step < limit; ++step) {
    llama_token token = llama_sampler_sample(chain, ctx, -1);
    if (llama_vocab_is_eog(vocab, token)) {
      break;
    }
    char piece[64];
    const int32_t n_piece = llama_token_to_piece(vocab, token, piece,
                                                 static_cast<int32_t>(sizeof(piece)), 0, false);
    if (n_piece > 0) {
      output.append(piece, static_cast<std::size_t>(n_piece));
    }
    if (output.size() >= 4096u) {
      break;
    }
    llama_batch next_batch = llama_batch_get_one(&token, 1);
    if (llama_decode(ctx, next_batch) != 0) {
      break;
    }
  }

  set_out(output);
  return 0;
}

}  // extern "C"

#else

#include <cstddef>
#include <cstdio>

extern "C" {

bool pradio_llama_is_compiled_in() {
  return false;
}

int pradio_llama_complete_json(const char* /*model_path*/,
                               const char* /*system_prompt*/,
                               const char* /*user_prompt*/,
                               int /*n_threads*/,
                               int /*n_ctx*/,
                               int /*max_tokens*/,
                               float /*temperature*/,
                               char* /*out_buf*/,
                               std::size_t /*out_cap*/,
                               char* err_buf,
                               std::size_t err_cap) {
  if (err_buf != nullptr && err_cap > 0) {
    std::snprintf(err_buf, err_cap,
                  "Embedded llama.cpp is not enabled in this build");
  }
  return -1;
}

}  // extern "C"

#endif
