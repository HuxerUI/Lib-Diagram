#pragma once

#include <array>
#include <string_view>

namespace preview {

inline constexpr std::array<std::string_view, 3> kSamples = {
    R"(flowchart TD
  A([New order]) --> B{In stock?}
  B -->|Yes| C[Pack items]
  B -->|No| D[Notify buyer]
  C --> E([Ship order])
  D --> F([Backorder])

  style E fill:#cfe,stroke:#298,color:#154
  style F fill:#fec,stroke:#e93,color:#841)",
    R"(sequenceDiagram
  actor Reader
  participant API as Library
  participant DB as Catalog
  Reader->>+API: Find book
  API->>+DB: Search by title
  DB-->>-API: Results
  alt Matches
    API-->>Reader: Book list
  else Empty
    API-->>Reader: Suggestions
  end
  deactivate API)",
    R"(classDiagram
  class Catalog {
    +String title
    +search(query) Book[]
  }
  class Book {
    +String isbn
    +String title
    +borrow()
  }
  Catalog "1" o-- "*" Book : lists
  Book <|-- Ebook
  Ebook : +int pages)",
};

} // namespace preview
