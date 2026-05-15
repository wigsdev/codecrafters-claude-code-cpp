#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <cpr/cpr.h>
#include <nlohmann/json.hpp>

using json = nlohmann::json;
namespace fs = std::filesystem;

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

  // 1. Initialize message history
  json messages = json::array({{{"role", "user"}, {"content", prompt}}});

  // 2. Define tools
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
                     {"required", {"file_path", "content"}}}}}}}};

  while (true) {
    json body = {{"model", "anthropic/claude-haiku-4.5"},
                 {"messages", messages},
                 {"tools", tools}};

    cpr::Response response =
        cpr::Post(cpr::Url{base_url + "/chat/completions"},
                  cpr::Header{{"Authorization", "Bearer " + api_key},
                              {"Content-Type", "application/json"}},
                  cpr::Body{body.dump()});

    if (response.status_code != 200) {
      std::cerr << "API Error: " << response.text << std::endl;
      return 1;
    }

    json result = json::parse(response.text);
    json assistant_msg = result["choices"][0]["message"];

    // OpenRouter sometimes returns "null" content, nlohmann handles this with
    // .is_null()
    messages.push_back(assistant_msg);

    // 3. Exit if no tool calls
    if (!assistant_msg.contains("tool_calls") ||
        assistant_msg["tool_calls"].is_null() ||
        assistant_msg["tool_calls"].empty()) {
      if (!assistant_msg["content"].is_null()) {
        std::cout << assistant_msg["content"].get<std::string>() << std::endl;
      }
      break;
    }

    // 4. Handle Tool Calls
    for (auto &tool_call : assistant_msg["tool_calls"]) {
      std::string name = tool_call["function"]["name"];
      std::string call_id = tool_call["id"];
      json args =
          json::parse(tool_call["function"]["arguments"].get<std::string>());
      std::string tool_output;

      if (name == "Read") {
        std::string path = args["file_path"];
        std::ifstream f(path);
        if (f) {
          std::stringstream ss;
          ss << f.rdbuf();
          tool_output = ss.str();
        } else {
          tool_output = "Error: File '" + path + "' not found.";
        }
      } else if (name == "Write") {
        std::string path = args["file_path"];
        if (fs::path(path).has_parent_path())
          fs::create_directories(fs::path(path).parent_path());
        std::ofstream f(path);
        if (f) {
          f << args["content"].get<std::string>();
          tool_output = "Success: File written to " + path;
        } else {
          tool_output = "Error: Could not write to " + path;
        }
      }

      messages.push_back({{"role", "tool"},
                          {"tool_call_id", call_id},
                          {"content", tool_output}});
    }
  }
  return 0;
}
