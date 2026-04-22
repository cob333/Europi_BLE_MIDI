#include "protocol/ble_midi_btstack.h"

#include <stdio.h>
#include <string.h>

#include "btstack.h"
#include "profile.h"

#define BLE_MIDI_DEVICE_NAME "EuroPi BLE MIDI"
#define BLE_MIDI_CONN_INTERVAL_MIN 6u
#define BLE_MIDI_CONN_INTERVAL_MAX 12u
#define BLE_MIDI_CONN_LATENCY 0u
#define BLE_MIDI_SUPERVISION_TIMEOUT 200u
static ble_midi_btstack_t *g_ble_midi_btstack;
static btstack_packet_callback_registration_t g_hci_event_callback_registration;

static const uint8_t g_ble_midi_adv_data[] = {
    2u, BLUETOOTH_DATA_TYPE_FLAGS, 0x06u,
    17u, BLUETOOTH_DATA_TYPE_COMPLETE_LIST_OF_128_BIT_SERVICE_CLASS_UUIDS,
    0x00u, 0xC7u, 0xC4u, 0x4Eu, 0xE3u, 0x6Cu, 0x51u, 0xA7u,
    0x33u, 0x4Bu, 0xE8u, 0xEDu, 0x5Au, 0x0Eu, 0xB8u, 0x03u,
    9u, BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME,
    'E', 'u', 'M', 'I', 'D', 'I', '2', 'W'
};

static uint8_t g_ble_midi_scan_response_data[] = {
    16u, BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME,
    'E', 'u', 'r', 'o', 'P', 'i', ' ', 'B', 'L', 'E', ' ', 'M', 'I', 'D', 'I'
};

static void ble_midi_btstack_start_advertising(ble_midi_btstack_t *ble) {
    uint16_t adv_int_min = 0x0030u;
    uint16_t adv_int_max = 0x0030u;
    uint8_t adv_type = 0u;
    bd_addr_t null_addr;

    if (ble == NULL || !ble->stack_ready) {
        return;
    }

    memset(null_addr, 0, sizeof(null_addr));

    gap_advertisements_set_params(adv_int_min, adv_int_max, adv_type, 0u, null_addr, 0x07u, 0x00u);
    gap_advertisements_set_data(sizeof(g_ble_midi_adv_data), (uint8_t *) g_ble_midi_adv_data);
    gap_scan_response_set_data(sizeof(g_ble_midi_scan_response_data), g_ble_midi_scan_response_data);
    gap_advertisements_enable(1);

    ble->advertising = true;
    printf("[BLE] advertising enabled as '%s'\n", BLE_MIDI_DEVICE_NAME);
}

static void ble_midi_btstack_packet_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    UNUSED(channel);
    UNUSED(size);

    if (packet_type != HCI_EVENT_PACKET || g_ble_midi_btstack == NULL) {
        return;
    }

    switch (hci_event_packet_get_type(packet)) {
        case BTSTACK_EVENT_STATE:
            if (btstack_event_state_get_state(packet) == HCI_STATE_WORKING) {
                g_ble_midi_btstack->stack_ready = true;
                ble_midi_btstack_start_advertising(g_ble_midi_btstack);
                printf("[BLE] stack ready\n");
            }
            break;

        case ATT_EVENT_CONNECTED:
            g_ble_midi_btstack->connected = true;
            g_ble_midi_btstack->advertising = false;
            g_ble_midi_btstack->conn_handle = att_event_connected_get_handle(packet);
            ble_midi_transport_set_conn_interval_units(g_ble_midi_btstack->transport, BLE_MIDI_CONN_INTERVAL_MAX);
            ble_midi_transport_reset_timing(g_ble_midi_btstack->transport, true);
            (void) gap_request_connection_parameter_update(
                g_ble_midi_btstack->conn_handle,
                BLE_MIDI_CONN_INTERVAL_MIN,
                BLE_MIDI_CONN_INTERVAL_MAX,
                BLE_MIDI_CONN_LATENCY,
                BLE_MIDI_SUPERVISION_TIMEOUT
            );
            printf("[BLE] connected\n");
            break;

        case HCI_EVENT_LE_META:
            switch (hci_event_le_meta_get_subevent_code(packet)) {
                case HCI_SUBEVENT_LE_CONNECTION_UPDATE_COMPLETE: {
                    if ((uint16_t) hci_subevent_le_connection_update_complete_get_connection_handle(packet) == g_ble_midi_btstack->conn_handle) {
                        ble_midi_transport_set_conn_interval_units(
                            g_ble_midi_btstack->transport,
                            hci_subevent_le_connection_update_complete_get_conn_interval(packet)
                        );
                    }
                    break;
                }

                default:
                    break;
            }
            break;

        case HCI_EVENT_DISCONNECTION_COMPLETE:
            g_ble_midi_btstack->connected = false;
            g_ble_midi_btstack->conn_handle = 0u;
            ble_midi_transport_reset_timing(g_ble_midi_btstack->transport, true);
            printf("[BLE] disconnected, restarting advertisement\n");
            ble_midi_btstack_start_advertising(g_ble_midi_btstack);
            break;

        default:
            break;
    }
}

static uint16_t ble_midi_btstack_att_read_callback(
    hci_con_handle_t connection_handle,
    uint16_t att_handle,
    uint16_t offset,
    uint8_t *buffer,
    uint16_t buffer_size
) {
    UNUSED(connection_handle);
    UNUSED(att_handle);
    UNUSED(offset);
    UNUSED(buffer);
    UNUSED(buffer_size);
    return 0u;
}

static int ble_midi_btstack_att_write_callback(
    hci_con_handle_t connection_handle,
    uint16_t att_handle,
    uint16_t transaction_mode,
    uint16_t offset,
    uint8_t *buffer,
    uint16_t buffer_size
) {
    UNUSED(connection_handle);
    UNUSED(transaction_mode);
    UNUSED(offset);

    if (g_ble_midi_btstack == NULL) {
        return 0;
    }

    if (att_handle == ATT_CHARACTERISTIC_7772E5DB_3868_4112_A1A9_F2669D106BF3_01_VALUE_HANDLE && buffer_size > 0u) {
        (void) ble_midi_transport_receive_packet(g_ble_midi_btstack->transport, buffer, (uint8_t) buffer_size);
    }
    return 0;
}

void ble_midi_btstack_init(ble_midi_btstack_t *ble, ble_midi_transport_t *transport) {
    memset(ble, 0, sizeof(*ble));

    ble->transport = transport;
    g_ble_midi_btstack = ble;

    l2cap_init();
    sm_init();
    sm_set_io_capabilities(IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    sm_set_authentication_requirements(0u);
    att_server_init(profile_data, ble_midi_btstack_att_read_callback, ble_midi_btstack_att_write_callback);

    g_hci_event_callback_registration.callback = ble_midi_btstack_packet_handler;
    hci_add_event_handler(&g_hci_event_callback_registration);
    att_server_register_packet_handler(ble_midi_btstack_packet_handler);

    hci_power_control(HCI_POWER_ON);
    printf("[BLE] power on requested\n");
}

bool ble_midi_btstack_is_connected(const ble_midi_btstack_t *ble) {
    return ble->connected;
}
