#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <cpr/cpr.h>
#include <nlohmann/json.hpp>

using json = nlohmann::json;
namespace fs = std::filesystem;

// Helper to execute shell commands and capture output
std::string exec_command(const char *cmd) {
  char buffer[128];
  std::string result = "";
#if defined(_WIN32)
  std::unique_ptr<FILE, decltype(&_pclose)> pipe(_popen(cmd, "r"), _pclose);
#else
  std::unique_ptr<FILE, decltype(&pclose)> pipe(popen(cmd, "r"), pclose);
#endif
  if (!pipe)
    return "Error: Failed to start command execution.";
  while (fgets(buffer, sizeof(buffer), pipe.get()) != nullptr) {
    result += buffer;
  }
  return result;
}

int main(int argc, char *argv[]) {
  if (argc < 3 || std::string(argv[1]) != "-p")
    return 1;

  std::string prompt = argv[2];
  const char *api_key_env = std::getenv("OPENROUTER_API_KEY");
  const char *base_url_env = std::getenv("OPENROUTER_BASE_URL");
  std::string api_key = api_key_env ? api_key_env : "";
  std::string base_url = base_url_env ? base_url_env : "https://openrouter.ai";

  if (api_key.empty())
    return 1;

  json messages = json::array({{{"role", "user"}, {"content", prompt}}});

  // 1. Define all three tools: Read, Write, and Bash
  json tools = {{{"type", "function"},
                 {"function",
                  {{"name", "Read"},
                   {"description", "Read a file"},
                   {"parameters",
                    {{"type", "object"},
                     {"properties", {{"file_path", {{"type", "string"}}}}},
                     {"required", {"file_path"}}}}}}},
                {{"type", "function"},
                 {"function",
                  {{"name", "Write"},
                   {"description", "Write a file"},
                   {"parameters",
                    {{"type", "object"},
                     {"properties",
                      {{"file_path", {{"type", "string"}}},
                       {"content", {{"type", "string"}}}}},
                     {"required", {"file_path", "content"}}}}}}},
                {{"type", "function"},
                 {"function",
                  {{"name", "Bash"},
                   {"description", "Execute a shell command"},
                   {"parameters",
                    {{"type", "object"},
                     {"properties", {{"command", {{"type", "string"}}}}},
                     {"required", {"command"}}}}}}}};

  while (true) {
    json body = {{"model", "anthropic/claude-haiku-4.5"},
                 {"messages", messages},
                 {"tools", tools}};

    cpr::Response response =
        cpr::Post(cpr::Url{base_url + "/chat/completions"},
                  cpr::Header{{"Authorization", "Bearer " + api_key},
                              {"Content-Type", "application/json"}},
                  cpr::Body{body.dump()});

    if (response.status_code != 200)
      return 1;

    json result = json::parse(response.text);
    json assistant_msg = result["choices"][0]["message"];
    messages.push_back(assistant_msg);

    if (!assistant_msg.contains("tool_calls") ||
        assistant_msg["tool_calls"].is_null() ||
        assistant_msg["tool_calls"].empty()) {
      if (!assistant_msg["content"].is_null()) {
        std::cout << assistant_msg["content"].get<std::string>() << std::endl;
      }
      break;
    }

    // 2. Handle Tool Calls
    for (auto &tool_call : assistant_msg["tool_calls"]) {
      std::string name = tool_call["function"]["name"];
      std::string call_id = tool_call["id"];
      json args =
          json::parse(tool_call["function"]["arguments"].get<std::string>());
      std::string tool_output;

      if (name == "Read") {
        std::ifstream f(args["file_path"].get<std::string>());
        if (f) {
          std::stringstream ss;
          ss << f.rdbuf();
          tool_output = ss.str();
        } else {
          tool_output = "Error: File not found.";
        }
      } else if (name == "Write") {
        std::string path = args["file_path"];
        if (fs::path(path).has_parent_path())
          fs::create_directories(fs::path(path).parent_path());
        std::ofstream f(path);
        f << args["content"].get<std::string>();
        tool_output = "Success";
      } else if (name == "Bash") {
        // 3. Execute the bash command
        tool_output = exec_command(args["command"].get<std::string>().c_str());
      }

      messages.push_back({{"role", "tool"},
                          {"tool_call_id", call_id},
                          {"content", tool_output}});
    }
  }
  return 0;
}