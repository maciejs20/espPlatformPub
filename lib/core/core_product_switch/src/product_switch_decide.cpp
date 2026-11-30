// Cross-product switch decision (product_switch_decide.h): keep, write the id, erase another product, or retry.

#include "product_switch_decide.h"

namespace product_switch
{
namespace
{
// Bits of the first `count` other products (count at most kMaxOthers).
std::uint32_t all_bits(std::size_t count)
{
  return count >= kMaxOthers ? 0xFFFFFFFFu : ((1u << count) - 1u);
}

// Index of the other product whose id is `id`; -1 when none has it.
std::int8_t index_of(std::string_view id, std::span<const Product> others)
{
  for (std::size_t i = 0; i < others.size() && i < kMaxOthers; ++i)
  {
    if (id == std::string_view(others[i].id))
    {
      return static_cast<std::int8_t>(i);
    }
  }
  return -1;
}
} // namespace

// The decision table of the header comment.
Decision decide(Stored stored, std::string_view stored_id, std::string_view own_id, std::span<const Product> others,
                std::uint32_t present_mask)
{
  Decision d;
  if (stored == Stored::Unreadable)
  {
    d.action = Action::Retry;
    return d;
  }
  if (stored == Stored::Id)
  {
    if (stored_id == own_id)
    {
      d.action = Action::Keep;
      return d;
    }
    d.stored_other = index_of(stored_id, others);
    if (d.stored_other >= 0)
    {
      d.action = Action::Erase;
      d.erase_mask = 1u << static_cast<std::uint32_t>(d.stored_other);
      return d;
    }
  }
  // No id, or an id no listed product has: a switch from a version without the id when another product left data.
  d.erase_mask = present_mask & all_bits(others.size());
  d.action = d.erase_mask != 0 ? Action::Erase : Action::WriteId;
  return d;
}

// Log names of the actions.
const char *action_name(Action action)
{
  switch (action)
  {
  case Action::Keep:
    return "keep";
  case Action::WriteId:
    return "write_id";
  case Action::Erase:
    return "erase";
  case Action::Retry:
    return "retry";
  }
  return "?";
}

} // namespace product_switch
