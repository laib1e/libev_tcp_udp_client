# libev TCP/UDP Echo Client

Неблокирующий интерактивный echo-client на C++11, POSIX sockets и libev. Клиент читает пользовательский ввод из `stdin` через `ev_io`, режет ввод по строкам и отправляет строку после нажатия Enter. Поддерживаются TCP и UDP protocol-классы.

## Что реализовано

- Общий event-класс:
  - владеет `ev_loop`;
  - владеет `stdin_watcher_`;
  - переводит `STDIN_FILENO` в non-blocking mode;
  - читает stdin через `read()`;
  - накапливает ввод в `line_buffer_`;
  - отправляет строку только после `\n`.

- TCP client:
  - неблокирующий socket;
  - asynchronous `connect()`;
  - обработка `EINPROGRESS`;
  - завершение connect через `getsockopt(SO_ERROR)`;
  - `read_watcher_` для ответа сервера;
  - `write_watcher_` для отложенной отправки;
  - `out_buffer_ + out_buffer_offset_` для частичных `send()`.

- UDP client:
  - один неблокирующий UDP socket;
  - одна строка stdin = одна UDP-датаграмма;
  - `sendto()` для отправки на адрес сервера;
  - `recvfrom()` для получения echo-ответа;
  - очередь исходящих датаграмм на случай `EAGAIN`.

## Архитектура

```text
Event<Protocol>
  ├── ev_loop* loop_
  ├── ev_io stdin_watcher_
  ├── vector<char> line_buffer_
  └── Protocol proto_

TCP protocol
  ├── Fd socket_
  ├── sockaddr_in server_addr_
  ├── ev_io read_watcher_
  ├── ev_io write_watcher_
  ├── bool connecting_
  ├── bool connected_
  ├── vector<char> out_buffer_
  └── size_t out_buffer_offset_

UDP protocol
  ├── Fd socket_
  ├── sockaddr_in server_addr_
  ├── ev_io read_watcher_
  ├── ev_io write_watcher_
  └── deque<vector<char>> datagrams
```

## Сборка

```bash
cmake -S . -B build
cmake --build build
```

Исполняемый файл:

```bash
./build/libev_tcp_udp_client
```

Если CMake нашёл системный `libev`, используется системная библиотека. Иначе собирается из `third_party/libev`.

## Запуск

В текущей версии транспорт выбирается в `main.cpp` через шаблонный параметр:

```cpp
auto client = std::unique_ptr<Event<UDP>>(new Event<UDP>("ip", port));
```

Для UDP:

```cpp
auto client = std::unique_ptr<Event<UDP>>(new Event<UDP>("ip", port));
```

Для TCP:

```cpp
auto client = std::unique_ptr<Event<TCP>>(new Event<TCP>("ip", port));
```

После изменения `main.cpp` пересоберите проект:

```bash
cmake --build build
./build/libev_tcp_udp_client
```

## Поведение ввода

Клиент работает в line-based режиме, похожем на `netcat`:

```text
ввёл строку
нажал Enter
строка отправлена
```

Для TCP строка добавляется в поток байтов. Для UDP строка становится отдельной датаграммой.

Пример:

```text
hello<Enter>
```

TCP отправляет bytes `hello\n` в stream. UDP отправляет одну datagram с payload `hello\n`.

## Важные детали реализации

### Почему не используется `std::cin`

`std::cin` / `std::getline()` могут заблокировать поток выполнения. Для ассинхронного клиента это плохо: пока программа ждёт ввод, сетевые события не обрабатываются. Поэтому `STDIN_FILENO` переводится в неблокирующий режим и читается через `ev_io` + `read()`.

### Почему TCP использует `connecting_ / connected_`

Неблокирующий `connect()` может вернуть:

```text
0             соединение установлено сразу
-1/EINPROGRESS подключение выполняется асинхронно
-1/other errno ошибка подключения
```

При `EINPROGRESS` клиент ждёт `EV_WRITE`, затем проверяет результат подключения через `getsockopt(SO_ERROR)`. Только после `SO_ERROR == 0` соединение считается установленным.

### Почему UDP не имеет состояния `connected_`

UDP не устанавливает соединение и не имеет события “сервер закрыл соединение”. Если сервер недоступен, UDP-клиент может продолжать отправлять датаграммы, просто не получая ответов. Детектирование “сервер не отвечает” требует отдельного timeout на уровне приложения.

### Почему используется очередь для UDP

UDP datagram должна отправляться целиком. Если `sendto()` возвращает `EAGAIN`, датаграмма сохраняется в очереди и отправляется позже из `write_cb`.

## Ограничения

- payload ограничен `MTU = 1400`.
- Нет reconnect-loop для TCP: если подключение не удалось, клиент завершает работу.
- Нет отдельного stdout watcher: вывод ответа сервера пишется напрямую через `write(STDOUT_FILENO, ...)`.
- В текущей версии выбор TCP/UDP и адреса сервера делается изменением `main.cpp`, а не CLI-аргументом.

## Что можно улучшить

- Добавить reconnect timer для TCP initial connect.
- Добавить timeout ожидания ответа для UDP.
- Добавить stdout buffering через отдельный watcher.