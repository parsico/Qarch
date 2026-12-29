<?php
/**
 * Qarch Desktop - Secure Peer-to-Peer Push & Share Relay
 * Version: 1.0.0
 *
 * Allows Qarch Desktop users to securely exchange encrypted proxy configs
 * and subscription URLs by User ID (e.g. QRCH-ABCD-1234).
 * Payloads older than 5 hours (18,000 seconds) are automatically expunged.
 */

declare(strict_types=1);

error_reporting(0);
ini_set('display_errors', '0');

// CORS Headers
header('Content-Type: application/json; charset=utf-8');
header('Access-Control-Allow-Origin: *');
header('Access-Control-Allow-Methods: GET, POST, OPTIONS');
header('Access-Control-Allow-Headers: Content-Type, X-Qarch-Client, X-Qarch-Version');
header('X-Content-Type-Options: nosniff');
header('X-Frame-Options: DENY');

if ($_SERVER['REQUEST_METHOD'] === 'OPTIONS') {
    http_response_code(200);
    exit(json_encode(['status' => 'ok']));
}

define('DATA_DIR', __DIR__ . DIRECTORY_SEPARATOR . 'data');
define('EXPIRY_SECONDS', 18000); // 5 hours

function json_res(bool $success, string $message, array $extra = [], int $http_code = 200): void {
    http_response_code($http_code);
    $response = array_merge([
        'success' => $success,
        'message' => $message,
        'server_time' => time(),
    ], $extra);
    echo json_encode($response, JSON_UNESCAPED_UNICODE | JSON_PRETTY_PRINT);
    exit;
}

function sanitize_id(?string $id): ?string {
    if (!$id) return null;
    $clean = trim($id);
    if (!preg_match('/^[A-Za-z0-9_-]{4,48}$/', $clean)) {
        return null;
    }
    return strtoupper($clean);
}

function init_storage(): void {
    if (!is_dir(DATA_DIR)) {
        mkdir(DATA_DIR, 0755, true);
        file_put_contents(DATA_DIR . DIRECTORY_SEPARATOR . '.htaccess', "Deny from all\n");
        file_put_contents(DATA_DIR . DIRECTORY_SEPARATOR . 'index.html', "");
    }
}

function prune_expired_messages(): int {
    if (!is_dir(DATA_DIR)) return 0;
    $now = time();
    $deleted = 0;

    $users = scandir(DATA_DIR);
    if (!$users) return 0;

    foreach ($users as $u) {
        if ($u === '.' || $u === '..' || $u === '.htaccess' || $u === 'index.html') continue;
        $user_dir = DATA_DIR . DIRECTORY_SEPARATOR . $u;
        if (!is_dir($user_dir)) continue;

        $files = scandir($user_dir);
        if (!$files) continue;

        $remaining = 0;
        foreach ($files as $f) {
            if ($f === '.' || $f === '..') continue;
            $fpath = $user_dir . DIRECTORY_SEPARATOR . $f;
            if (is_file($fpath)) {
                $mtime = filemtime($fpath);
                if (($now - $mtime) > EXPIRY_SECONDS) {
                    @unlink($fpath);
                    $deleted++;
                } else {
                    $remaining++;
                }
            }
        }
        if ($remaining === 0) {
            @rmdir($user_dir);
        }
    }
    return $deleted;
}

init_storage();
// Run fast probabilistic cleanup pass
if (mt_rand(1, 10) === 1) {
    prune_expired_messages();
}

// Parse input (supports JSON body and POST fields)
$raw_input = file_get_contents('php://input');
$json_data = json_decode($raw_input, true) ?? [];
$action = $_REQUEST['action'] ?? $json_data['action'] ?? 'status';

switch ($action) {
    case 'status':
    case 'ping':
        json_res(true, 'Qarch Push Relay is online and ready.', [
            'version' => '1.0.0',
            'expiry_hours' => 5,
            'max_payload_kb' => 64
        ]);
        break;

    case 'send':
        $sender_id = sanitize_id($_REQUEST['sender_id'] ?? $json_data['sender_id'] ?? null);
        $target_id = sanitize_id($_REQUEST['target_id'] ?? $json_data['target_id'] ?? null);
        $type      = trim((string)($_REQUEST['type'] ?? $json_data['type'] ?? 'profile'));
        $title     = trim((string)($_REQUEST['title'] ?? $json_data['title'] ?? 'Shared Config'));
        $payload   = trim((string)($_REQUEST['payload'] ?? $json_data['payload'] ?? ''));

        if (!$target_id) {
            json_res(false, 'Invalid or missing target_id. Format: QRCH-XXXX-XXXX', [], 400);
        }
        if (empty($payload)) {
            json_res(false, 'Payload cannot be empty.', [], 400);
        }
        if (strlen($payload) > 65536) {
            json_res(false, 'Payload exceeds maximum allowed size (64 KB).', [], 413);
        }

        $target_dir = DATA_DIR . DIRECTORY_SEPARATOR . $target_id;
        if (!is_dir($target_dir)) {
            mkdir($target_dir, 0755, true);
        }

        // Limit inbox size per target to prevent spam (max 20 pending)
        $inbox = glob($target_dir . DIRECTORY_SEPARATOR . '*.json');
        if ($inbox && count($inbox) >= 20) {
            json_res(false, 'Target user inbox is currently full. Try again later.', [], 429);
        }

        $msg_id = sprintf('msg_%s_%s', time(), bin2hex(random_bytes(4)));
        $msg_record = [
            'id' => $msg_id,
            'sender_id' => $sender_id ?: 'ANONYMOUS',
            'target_id' => $target_id,
            'type' => in_array($type, ['profile', 'subscription', 'bundle']) ? $type : 'profile',
            'title' => substr($title, 0, 128),
            'payload' => $payload,
            'created_at' => time(),
            'expires_at' => time() + EXPIRY_SECONDS
        ];

        $file_path = $target_dir . DIRECTORY_SEPARATOR . $msg_id . '.json';
        if (file_put_contents($file_path, json_encode($msg_record, JSON_UNESCAPED_UNICODE)) === false) {
            json_res(false, 'Failed to save message on server.', [], 500);
        }

        json_res(true, 'Message delivered to relay successfully.', [
            'msg_id' => $msg_id,
            'target_id' => $target_id,
            'expires_in_seconds' => EXPIRY_SECONDS
        ]);
        break;

    case 'receive':
    case 'poll':
        $user_id = sanitize_id($_REQUEST['user_id'] ?? $json_data['user_id'] ?? null);
        if (!$user_id) {
            json_res(false, 'Invalid or missing user_id.', [], 400);
        }

        $user_dir = DATA_DIR . DIRECTORY_SEPARATOR . $user_id;
        if (!is_dir($user_dir)) {
            json_res(true, 'No incoming messages.', ['messages' => [], 'count' => 0]);
        }

        $files = glob($user_dir . DIRECTORY_SEPARATOR . '*.json');
        $messages = [];
        $now = time();

        if ($files) {
            foreach ($files as $f) {
                $content = file_get_contents($f);
                if (!$content) continue;
                $row = json_decode($content, true);
                if (!$row || !isset($row['created_at'])) {
                    @unlink($f);
                    continue;
                }
                if (($now - $row['created_at']) > EXPIRY_SECONDS) {
                    @unlink($f);
                    continue;
                }
                $messages[] = $row;
            }
        }

        json_res(true, 'Inbox retrieved successfully.', [
            'messages' => $messages,
            'count' => count($messages)
        ]);
        break;

    case 'ack':
    case 'delete':
        $user_id = sanitize_id($_REQUEST['user_id'] ?? $json_data['user_id'] ?? null);
        $msg_id  = trim((string)($_REQUEST['msg_id'] ?? $json_data['msg_id'] ?? ''));

        if (!$user_id || empty($msg_id)) {
            json_res(false, 'Missing user_id or msg_id.', [], 400);
        }

        // Sanitize msg_id
        if (!preg_match('/^msg_[0-9]+_[a-f0-9]+$/', $msg_id)) {
            json_res(false, 'Invalid message ID format.', [], 400);
        }

        $fpath = DATA_DIR . DIRECTORY_SEPARATOR . $user_id . DIRECTORY_SEPARATOR . $msg_id . '.json';
        if (file_exists($fpath)) {
            @unlink($fpath);
            json_res(true, 'Message acknowledged and deleted from relay.', ['msg_id' => $msg_id]);
        } else {
            json_res(true, 'Message already removed or expired.', ['msg_id' => $msg_id]);
        }
        break;

    case 'cleanup':
        $deleted = prune_expired_messages();
        json_res(true, "Cleanup finished. Pruned $deleted expired messages.", ['deleted_count' => $deleted]);
        break;

    default:
        json_res(false, "Unknown action: '$action'. Supported: status, send, receive, ack, cleanup.", [], 400);
        break;
}
