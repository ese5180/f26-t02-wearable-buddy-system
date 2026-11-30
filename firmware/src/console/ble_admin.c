/* SPDX-License-Identifier: Apache-2.0 */
/* Local USB recovery for the counselor's BLE connections and stored bonds. */
#include <errno.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci_types.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include "presence.h"

struct link_status {
	unsigned connected;
	unsigned security_level;
	int disconnect_result;
};

static void bg_ble_admin_count_bond(const struct bt_bond_info *info, void *user_data)
{
	ARG_UNUSED(info);
	++*(unsigned *)user_data;
}

static void bg_ble_admin_read_link(struct bt_conn *conn, void *user_data)
{
	struct bt_conn_info info;
	if (bt_conn_get_info(conn, &info) == 0 && info.state == BT_CONN_STATE_CONNECTED) {
		struct link_status *status = user_data;
		++status->connected;
		status->security_level = bt_conn_get_security(conn);
	}
}

static void bg_ble_admin_disconnect_link(struct bt_conn *conn, void *user_data)
{
	struct bt_conn_info info;
	if (bt_conn_get_info(conn, &info) == 0 && info.state == BT_CONN_STATE_CONNECTED) {
		struct link_status *status = user_data;
		status->disconnect_result = bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
	}
}

static int bg_ble_admin_command(const struct shell *shell, size_t argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "status") == 0) {
		struct link_status status = {0};
		unsigned bonds = 0;
		bt_conn_foreach(BT_CONN_TYPE_LE, bg_ble_admin_read_link, &status);
		bt_foreach_bond(BT_ID_DEFAULT, bg_ble_admin_count_bond, &bonds);
		shell_print(shell, "ble connected=%u security=%u bonds=%u capacity=%u advertising=%u",
			    status.connected, status.security_level, bonds, CONFIG_BT_MAX_PAIRED,
			    bg_presence_status().advertising);
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "disconnect") == 0) {
		struct link_status status = {.disconnect_result = -ENOTCONN};
		bt_conn_foreach(BT_CONN_TYPE_LE, bg_ble_admin_disconnect_link, &status);
		shell_print(shell, "ble disconnect result=%d", status.disconnect_result);
		return status.disconnect_result;
	}
	if (argc == 3 && strcmp(argv[1], "forget") == 0 && strcmp(argv[2], "all") == 0) {
		if (bg_presence_status().connected) {
			shell_error(shell, "Disconnect the BLE client before forgetting its bonds.");
			return -EBUSY;
		}
		int rc = bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY);
		shell_print(shell, "ble forget result=%d", rc);
		return rc;
	}
	return -EINVAL;
}

SHELL_CMD_ARG_REGISTER(bg_ble, NULL, "status | disconnect | forget all", bg_ble_admin_command, 2, 1);
