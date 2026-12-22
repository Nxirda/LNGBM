#include "cli.hpp"

int main(int argc, char **argv) {
  std::vector<std::string_view> const args(argv + 1, argv + argc);
  return onodrim::cli::run(args, std::cout, std::cerr);
}
