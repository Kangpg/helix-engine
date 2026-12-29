#ifndef HELIX_C_H
#define HELIX_C_H

/* C에서 Helix 서버를 제어하는 함수를 제공한다. */

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(HELIX_BUILD_DLL)
#    define HELIX_API __declspec(dllexport)
#  elif defined(HELIX_USE_DLL)
#    define HELIX_API __declspec(dllimport)
#  else
#    define HELIX_API
#  endif
#else
#  define HELIX_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* 라이브러리 버전을 조회한다. */
#define HELIX_ABI_VERSION 2
HELIX_API uint32_t helix_abi_version(void);

/* 세션 ID와 서버 작업 결과 */
typedef uint64_t helix_session_id;

typedef enum helix_status
{
	HELIX_OK = 0,
	HELIX_ERR_CONFIG = 1,
	HELIX_ERR_ALREADY_RUNNING = 2,
	HELIX_ERR_NOT_RUNNING = 3,
	HELIX_ERR_INVALID_SESSION = 4,
	HELIX_ERR_BACKPRESSURE_FULL = 5,
	HELIX_ERR_TRANSPORT = 6,
	HELIX_ERR_INTERNAL = 7,
	HELIX_ERR_INVALID_ARG = 8,
	HELIX_ERR_NOT_FOUND = 9,        /* 키를 찾지 못함 */
} helix_status;

typedef enum helix_close_reason
{
	HELIX_CLOSE_NORMAL = 0,
	HELIX_CLOSE_PEER = 1,
	HELIX_CLOSE_IDLE_TIMEOUT = 2,
	HELIX_CLOSE_IO_ERROR = 3,
	HELIX_CLOSE_PROTOCOL_ERROR = 4,
	HELIX_CLOSE_SERVER_SHUTDOWN = 5,
	HELIX_CLOSE_KICKED = 6,
} helix_close_reason;

/* 콜백 중에 읽을 수 있는 메시지 데이터 */
typedef struct helix_bytes
{
	const uint8_t* data;
	size_t         len;
} helix_bytes;

/* 서버 핸들 */
typedef struct helix_server helix_server;

/* 사용자가 등록하는 콜백 */
typedef void (*helix_on_connect_fn)(void* ctx, helix_session_id sid);
typedef void (*helix_on_message_fn)(void* ctx, helix_session_id sid, helix_bytes msg);
typedef void (*helix_on_disconnect_fn)(void* ctx, helix_session_id sid, helix_close_reason reason);
/* 새 데이터 버전을 전달한다. */
typedef void (*helix_on_data_version_fn)(void* ctx, const char* channel, uint64_t version);

typedef struct helix_callbacks
{
	helix_on_connect_fn      on_connect;
	helix_on_message_fn      on_message;       /* 수신 메시지 처리 필수 */
	helix_on_disconnect_fn   on_disconnect;
	void*                    ctx;              /* 콜백에 전달할 사용자 데이터 */
	helix_on_data_version_fn on_data_version;
} helix_callbacks;

/* 설정 파일과 환경변수를 읽어 서버를 생성한다. */
HELIX_API helix_status helix_server_create(const char* config_path, helix_server** out);

HELIX_API helix_status helix_server_set_callbacks(helix_server* s, helix_callbacks cb);

/* 서버를 실행하고 종료를 기다린다. */
HELIX_API helix_status helix_server_run(helix_server* s);

/* 서버 종료를 요청한다. */
HELIX_API helix_status helix_server_stop(helix_server* s);

HELIX_API void helix_server_destroy(helix_server* s);

/* 세션에 메시지를 보낸다. */
HELIX_API helix_status helix_session_send(helix_server* s, helix_session_id sid, helix_bytes msg);

HELIX_API helix_status helix_session_close(helix_server* s, helix_session_id sid, helix_close_reason reason);

/* 상대방의 주소와 포트를 조회한다. */
HELIX_API helix_status helix_session_remote(helix_server* s, helix_session_id sid,
                                            char* ip_buf, size_t ip_buf_len, uint16_t* port);

HELIX_API size_t helix_server_session_count(helix_server* s);

/* 세션 ID로 메시지를 전달한다. */
HELIX_API helix_status helix_session_route(helix_server* s, helix_session_id target, helix_bytes msg);

/* 모든 노드에 데이터 버전을 알린다. */
HELIX_API helix_status helix_cluster_publish_data_version(helix_server* s, const char* channel, uint64_t version);

/* 노드 간에 공유할 값을 저장한다. */
HELIX_API helix_status helix_cluster_kv_set(helix_server* s, const char* key, helix_bytes value, uint32_t ttl_sec);

/* 공유 값을 버퍼에 복사하고 원래 길이를 반환한다. */
HELIX_API helix_status helix_cluster_kv_get(helix_server* s, const char* key,
                                            uint8_t* buf, size_t buf_len, size_t* out_len);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* HELIX_C_H */
