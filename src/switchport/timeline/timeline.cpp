#include "switchport/timeline/timeline.h"

#include <format>
#include <iterator>

namespace switchport {

void Timeline::add(const Span &span) {
  const std::lock_guard lock(mutex_);
  if (spans_.size() < kSpans) {
    spans_.push_back(span);
    return;
  }
  spans_[next_] = span;
  next_ = (next_ + 1) % kSpans;
}

std::string Timeline::describe() const {
  std::vector<Span> spans;
  std::size_t first = 0;
  {
    const std::lock_guard lock(mutex_);
    spans = spans_;
    first = next_;
  }
  std::string text;
  for (std::size_t index = 0; index < spans.size(); ++index) {
    const Span &span = spans[(first + index) % spans.size()];
    std::format_to(std::back_inserter(text),
                   "{} {} {} {} {} {} {}\n",
                   span.track,
                   span.id,
                   span.reason,
                   span.ready,
                   span.begin,
                   span.end,
                   span.woken_by);
  }
  return text;
}

} // namespace switchport
