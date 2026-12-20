#pragma once

#include <array>
#include <string_view>

namespace preview {

inline constexpr std::array<std::string_view, 11> kSamples = {
    R"(flowchart TD
  A([New order]) --> B{In stock?}
  B -->|Yes| C[Pack items]
  B -->|No| D[Notify buyer]
  C --> E([Ship order])
  D --> F([Backorder])
  F -->|Restocked| B

  style E fill:#cfe,stroke:#298,color:#154
  style F fill:#fec,stroke:#e93,color:#841)",
    R"(sequenceDiagram
  actor Reader
  participant API as Library
  participant DB as Catalog
  Reader->>+API: Find book
  loop Each page
    API->>+DB: Search by title
    DB-->>-API: Results
  end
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
    R"(stateDiagram-v2
  state "Editorial review" as Workflow {
    [*] --> Review
    state decision <<choice>>
    Review --> decision : Submit
    decision --> Approved : Pass
    decision --> Rejected : Fail
    Approved --> [*]
    Rejected --> [*]
  }

  style Approved fill:#cfe,stroke:#298,color:#154
  style Rejected fill:#fee,stroke:#e77,color:#833)",
    R"(erDiagram
  READER ||--o{ LOAN : borrows
  BOOK ||..o{ LOAN : appears in
  READER {
    int id PK
    string name
    string email UK
  }
  BOOK {
    int id PK
    string title
    string isbn UK
  }
  LOAN {
    int id PK
    int reader_id FK
    int book_id FK
    date due_at
  })",
    R"(usecase
  direction LR
  actor Reader
  actor Staff("Librarian")
  systemBoundary "Library services"
    Search("Find books")
    Renew("Renew loan")
    Lend("Issue book")
    ReturnBook("Return book")
    Check("Check account")
  end
  Reader -- Search
  Reader -- Renew
  Staff -- Lend
  Staff -- ReturnBook
  Renew ..> : include Check
  Lend ..> : include Check)",
    R"(mindmap
  root(Library)
    readers(Readers)
      Renew loan
    staff(Librarians)
      Issue book
      Return book
    books(Collection)
      Stock check
    alerts(Alerts)
      Due dates
      Reserved books ready for collection
      Overdue loans
      Loan receipts)",
    R"(architecture
  group lib(cloud)[Library]
  service web(internet)[Readers]
  service desk(internet)[Staff]
  service catalog(server)[Search] in lib
  service loan(server)[Loans] in lib
  service books(database)[Catalog] in lib
  service records(database)[Ledger] in lib

  web:R --> L:catalog
  desk:R --> L:loan
  catalog:R --> L:books
  loan:R --> L:records
  loan:T --> B:catalog
  loan:R --> L:books)",
    R"(gantt
  title Library launch
  dateFormat YYYY-MM-DD
  axisFormat %m/%d
  todayMarker off
  section Design
  Loan rules :done, rules, 2026-03-02, 3d
  Prototype :done, ux, 2026-03-02, 5d
  section Build
  Loan API :active, api, after rules, 7d
  Reader UI :active, ui, after ux, 6d
  section Release
  Integration :crit, qa, after api ui, 4d
  Go live :milestone, live, after qa, 0d)",
    R"(requirementDiagram
  direction TB
  requirement Renewal {
    id: "R-01"
    text: "Readers can renew loans online"
    risk: medium
    verifymethod: demonstration
  }
  functionalRequirement Holds {
    id: "R-02"
    text: "Block renewals for reserved books"
    risk: high
    verifymethod: test
  }
  functionalRequirement DueDate {
    id: "R-03"
    text: "Extend the due date by 14 days"
    risk: medium
    verifymethod: test
  }
  element HoldAPI {
    type: API
    docref: "GET /holds"
  }
  element RenewalTests {
    type: Test suite
    docref: "TS-07"
  }
  element Calendar {
    type: Service
    docref: "Due date rules"
  }
  Renewal - contains -> Holds
  Renewal - contains -> DueDate
  HoldAPI - satisfies -> Holds
  RenewalTests - verifies -> Holds
  RenewalTests - verifies -> DueDate
  Calendar - satisfies -> DueDate)",
    R"(swimlane TB
  subgraph reader [Reader]
    A([Request renewal])
    E([Hold notice])
    H([View new date])
  end
  subgraph loan [Loan desk]
    B[Check loan]
    D{On hold?}
    G[Update due date]
  end
  subgraph catalog [Catalog]
    C[Find reservations]
    F[Record renewal]
  end
  A --> B
  B --> C
  C --> D
  D -->|Yes| E
  D -->|No| F
  F --> G
  G --> H)",
};

struct PlantSample {
  std::size_t family;
  std::string_view source;
};

inline constexpr std::array kPlantSamples = {
    PlantSample{1, R"(@startuml
actor Reader
box "Library services" #LightBlue
control "Library" as API
entity "Catalog" as DB
end box

== Search ==
Reader -> API : Find book
activate API
API -> API : Normalize title
activate API
API -> DB : Search by title
activate DB
return Results
deactivate API
... Matching titles ...
alt Matches
  create queue "Updates" as Q
  API -> Q : Publish
  Q --> Reader : Book list
  destroy Q
else Empty
  API --> Reader : Suggestions
end
deactivate API
@enduml)"},
    PlantSample{2, R"(@startuml
class Catalog {
  +title : String
  +search(query) : Book[]
}
class Book {
  +isbn : String
  +title : String
  +borrow()
}
Catalog "1" o-- "*" Book : lists
hide empty members
class Ebook extends Book #AliceBlue
Ebook : +pages : int
@enduml)"},
    PlantSample{3, R"(@startuml
[*] --> Review
state decision <<choice>>
Review : Check application
Review -down-> decision : Submit
decision --> Approved : Pass
decision --> Rejected : Fail
Approved --> [*]
Rejected --> [*]
@enduml)"},
    PlantSample{5, R"(@startuml
left to right direction
actor Reader
actor "Librarian" as Staff
rectangle "Library" {
  usecase "Find books" as Search
  usecase "Renew loan" as Renew
  usecase "Issue book" as Lend
  usecase "Return book" as Return
  usecase "Check account" as Check
}
Reader -right-> Search
Reader -- Renew
Staff -- Lend
Staff -- Return
Renew ..> Check : <<include>>
Lend ..> Check : <<include>>
note right of Check : Valid card required
@enduml)"},
    PlantSample{4, R"(@startuml
entity "Library card" as Card {
  * id : int <<PK>>
  --
  * reader : string
  expires : date
}
entity Loan {
  * id : int <<PK>>
  --
  * card_id : int <<FK>>
  * due : date
}
Card ||--o{ Loan : records
@enduml)"},
    PlantSample{6, R"(@startmindmap
* Library
**[#dbeafe] Services
***_ Borrow
***_ Renew
** Events
***_ Book club
left side
**[#d1fae5] Catalog
***_ Books
***_ Journals
** Digital
***_ Audiobooks
***_ Online journals and research archives
@endmindmap)"},
    PlantSample{11, R"(@startuml
start
:Scan card;
partition "Member check" {
  :Check account;
  note right: Card and expiry
}
switch (Valid?)
case (Yes)
  fork
    #d1fae5:Save loan;
  fork again
    #dbeafe:Send receipt;
  end fork
case (No)
  #ffedd5:Renew card;
endswitch
stop
@enduml)"},
    PlantSample{12, R"(@startuml
[Reader app] as App
() "API" as API
component "Library" {
  portin Requests
  component "Loan service" as Loans #dbeafe
  [Catalog] as Books
  portout Records
  Requests --> Loans
  Loans ..> Books : checks
  Loans --> Records
}
database "Loan store" as DB
App --> API : HTTPS
API -- Requests
Records --> DB
@enduml)"},
    PlantSample{8, R"(@startgantt
title Digital library launch
Project starts 2026-03-02
-- Prepare --
[Catalog audit] as [Audit] lasts 4 days and is 100% completed
  [Import titles] as [Import] requires 1 week
  [Import] starts at [Audit]'s end
[Import] is 60% completed
-- Launch --
[Verify search] as [Test] starts at [Import]'s end and lasts 3 days
[Go live] happens at [Test]'s end
@endgantt)"},
    PlantSample{10, R"(@startuml
|Reader|
start
:Request loan;
|Loan desk|
:Scan card;
note right: Member ID
if (Valid?) then (Yes)
  |Catalog|
  #d1fae5:Record loan;
else (No)
  |Reader|
  :Update card;
  |Loan desk|
endif
stop
@enduml)"},
};

} // namespace preview
