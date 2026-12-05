// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.


#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static void fixture_free(void *memory);
#define free fixture_free
#include "usb_uhf.c"
#undef free

static bool corrupt_descriptor, complete_commands = true, drain_transfers;
static unsigned clients, devices, freed, closed, released;
static esp_err_t close_result, deregister_result;
static bool task_failure, client_failure, queue_failure, inside_worker, handed_off;
static bool task_created, worker_exited, root_quiesced;
static unsigned allocated, queue_allocated, queue_freed, library_calls, library_drains;
static unsigned uninstall_calls, uninstall_failures, task_delays, allocation_failure;
static uint32_t pending_flags;
static void (*task_entry)(void *);
static int64_t clock_us;
static uint8_t device_ep0_size = 64;
static unsigned control_submits;
void fixture_enter_critical(portMUX_TYPE *lock) { assert(*lock==0);*lock=1; }
void fixture_exit_critical(portMUX_TYPE *lock) { assert(*lock==1);*lock=0; }
static uint8_t config_bytes[] = {
  9,2,0,0,2,1,0,0x80,50,
  9,4,0,0,2,3,0,0,0, 9,0x21,0x11,1,0,1,0x22,34,0,
  7,5,0x81,3,64,0,1, 7,5,0x01,3,64,0,1,
  9,4,1,0,1,3,0,1,0, 9,0x21,0x11,1,0,1,0x22,63,0,
  7,5,0x82,3,8,0,1,
};
/* Independent IOUSBDeviceInterface.GetConfigurationDescriptorPtr capture, 2026-12-03. */
static const uint8_t captured_a7_config[] = {
  0x09,0x02,0x52,0x00,0x02,0x01,0x00,0xc0,0x32,0x09,0x04,0x00,0x00,0x02,0x03,0x00,
  0x00,0x00,0x09,0x21,0x11,0x01,0x00,0x01,0x22,0x22,0x00,0x07,0x05,0x82,0x03,0x40,
  0x00,0x01,0x07,0x05,0x01,0x03,0x40,0x00,0x01,0x09,0x04,0x01,0x00,0x01,0x03,0x00,
  0x01,0x00,0x09,0x21,0x11,0x01,0x00,0x01,0x22,0x3f,0x00,0x07,0x05,0x81,0x03,0x08,
  0x00,0x0a,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
  0x00,0x00,
};
static const uint8_t *active_config=config_bytes;
static void library_call(void) {
  assert(!handed_off || inside_worker || worker_exited || !task_created);
  library_calls++;
}
static void fixture_free(void *memory) {
  assert(!task_created || (worker_exited && atomic_load(&s_daemon_done)));
  if(memory) queue_freed++;
  free(memory);
}
void *heap_caps_calloc(size_t n,size_t size,unsigned caps) { (void)caps;if(queue_failure)return NULL;queue_allocated++;return calloc(n,size); }
int xTaskCreatePinnedToCoreWithCaps(void (*a)(void *),const char *b,unsigned c,void *d,unsigned e,void *f,unsigned g,unsigned h) { (void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;task_entry=a;if(task_failure)return 0;task_created=true;return pdPASS; }
void vTaskDeleteWithCaps(void *arg) { assert(arg==NULL&&inside_worker&&atomic_load(&s_daemon_done));worker_exited=true; }
void vTaskDelay(unsigned ticks) { assert(inside_worker&&ticks>0);task_delays++;assert(task_delays<10); }
int64_t esp_timer_get_time(void) { clock_us+=10000;return clock_us; }
esp_err_t usb_host_install(const usb_host_config_t *c) { library_call();(void)c;return ESP_OK; }
esp_err_t usb_host_uninstall(void) {
  library_call();uninstall_calls++;
  assert(root_quiesced&&!clients&&!devices&&!pending_flags);
  assert(!task_created||inside_worker);
  if(uninstall_failures){uninstall_failures--;pending_flags=USB_HOST_LIB_EVENT_FLAGS_ALL_FREE;return ESP_ERR_INVALID_STATE;}
  return ESP_OK;
}
esp_err_t usb_host_lib_info(usb_host_lib_info_t *i) { library_call();i->num_clients=clients;i->num_devices=devices;return ESP_OK; }
esp_err_t usb_host_device_free_all(void) { library_call();assert(!clients);if(devices){devices=0;pending_flags|=USB_HOST_LIB_EVENT_FLAGS_ALL_FREE;}return ESP_OK; }
esp_err_t usb_host_lib_handle_events(unsigned wait,uint32_t *flags) { library_call();(void)wait;library_drains++;if(flags)*flags=pending_flags;pending_flags=0;return ESP_OK; }
esp_err_t usb_host_lib_set_root_port_power(bool enabled) { library_call();assert(!enabled);root_quiesced=true;return ESP_OK; }
esp_err_t usb_host_client_register(const usb_host_client_config_t *c,usb_host_client_handle_t *out) { library_call();(void)c;if(client_failure)return ESP_ERR_NO_MEM;*out=(void *)1;clients=1;return ESP_OK; }
esp_err_t usb_host_client_deregister(usb_host_client_handle_t c) { library_call();assert(c);if(!deregister_result){clients=0;pending_flags|=USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS;}return deregister_result; }
esp_err_t usb_host_client_handle_events(usb_host_client_handle_t c,unsigned wait) { library_call();(void)c;(void)wait;if(drain_transfers){ for(unsigned i=0;i<UHF_TRANSFERS;i++)if(s_transfers[i].is_pending)completed(s_transfers[i].transfer);if(s_output_pending)completed(s_output);if(s_control_pending)completed(s_control); }return ESP_OK; }
esp_err_t usb_host_device_open(usb_host_client_handle_t c,uint8_t a,usb_device_handle_t *out) { (void)c;(void)a;*out=(void *)2;devices=1;return ESP_OK; }
esp_err_t usb_host_device_close(usb_host_client_handle_t c,usb_device_handle_t d) { assert(c&&d);closed++;return close_result; }
esp_err_t usb_host_get_device_descriptor(usb_device_handle_t d,const usb_device_desc_t **out) { (void)d;static usb_device_desc_t desc={.idVendor=USB_UHF_VID,.idProduct=USB_UHF_PID};desc.bMaxPacketSize0=device_ep0_size;*out=&desc;return ESP_OK; }
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t d,const usb_config_desc_t **out) { (void)d;*out=(const usb_config_desc_t *)active_config;return ESP_OK; }
esp_err_t usb_host_interface_claim(usb_host_client_handle_t c,usb_device_handle_t d,uint8_t i,uint8_t a) { (void)c;(void)d;(void)i;(void)a;return ESP_OK; }
esp_err_t usb_host_interface_release(usb_host_client_handle_t c,usb_device_handle_t d,uint8_t i) { (void)c;(void)d;(void)i;released++;return ESP_OK; }
esp_err_t usb_host_endpoint_halt(usb_device_handle_t d,uint8_t ep) { assert(d&&ep);return ESP_OK; }
esp_err_t usb_host_endpoint_flush(usb_device_handle_t d,uint8_t ep) { assert(d&&ep);return ESP_OK; }
esp_err_t usb_host_transfer_alloc(size_t bytes,int iso,usb_transfer_t **out) { assert(!iso);if(allocation_failure&&allocated+1==allocation_failure)return ESP_ERR_NO_MEM;*out=calloc(1,sizeof(**out));assert(*out);(*out)->data_buffer=calloc(1,bytes);(*out)->data_buffer_size=bytes;assert((*out)->data_buffer);allocated++;return ESP_OK; }
esp_err_t usb_host_transfer_free(usb_transfer_t *x) { assert(!task_created||(worker_exited&&atomic_load(&s_daemon_done)));if(x){free(x->data_buffer);free(x);freed++;}return ESP_OK; }
esp_err_t usb_host_transfer_submit(usb_transfer_t *x) { if(x==s_output&&complete_commands){x->actual_num_bytes=x->num_bytes;x->status=0;x->callback(x);}return ESP_OK; }
esp_err_t usb_host_transfer_submit_control(usb_host_client_handle_t c,usb_transfer_t *x) {
  assert(c);
  usb_setup_packet_t *setup=(void *)x->data_buffer;
  assert(setup->bmRequestType==0x81&&setup->bRequest==UHF_GET_DESCRIPTOR);
  assert(setup->wValue==0x2200&&setup->wIndex<=1);
  unsigned packet_bytes=atomic_load(&s_ep0_packet_bytes);
  unsigned expected=setup->wIndex==1?63:34;
  assert(setup->wLength==expected);
  assert(x->num_bytes==8+(int)((expected+packet_bytes-1)/packet_bytes*packet_bytes));
  assert((unsigned)x->num_bytes<=x->data_buffer_size);
  control_submits++;
  const uint8_t *src=setup->wIndex==1?KEYBOARD_DESCRIPTOR:VENDOR_DESCRIPTOR;
  memcpy(x->data_buffer+8,src,setup->wLength);
  if(corrupt_descriptor)x->data_buffer[8]^=1;
  // The device returns exactly wLength even though the receive capacity is rounded.
  if(complete_commands){x->actual_num_bytes=8+setup->wLength;x->status=0;x->callback(x);}
  return ESP_OK;
}
static void input(unsigned index,uint8_t value) {
  usb_uhf_transfer_t *slot=&s_transfers[index];
  slot->transfer->actual_num_bytes=s_interfaces[slot->kind].packet_bytes;
  memset(slot->transfer->data_buffer,value,slot->transfer->actual_num_bytes);
  completed(slot->transfer);
}
static void finish_worker(void) {
  assert(task_created&&task_entry&&atomic_load(&s_daemon_stop)&&!worker_exited);
  inside_worker=true;
  task_entry(NULL);
  inside_worker=false;
  assert(worker_exited&&atomic_load(&s_daemon_done));
}
static void reset_fixture(void) {
  assert(s_queue==NULL&&s_client==NULL&&!s_has_host);
  clients=devices=freed=closed=released=allocated=queue_allocated=queue_freed=0;
  library_calls=library_drains=uninstall_calls=uninstall_failures=task_delays=allocation_failure=0;
  task_failure=client_failure=queue_failure=inside_worker=handed_off=false;
  task_created=worker_exited=root_quiesced=false;
  close_result=deregister_result=ESP_OK;
  pending_flags=0;task_entry=NULL;drain_transfers=true;
  device_ep0_size=64;control_submits=0;corrupt_descriptor=false;active_config=config_bytes;
}
static void test_report_receive_lengths(void) {
  static const uint8_t packets[]={8,16,32,64};
  static const unsigned vendor_receive[]={40,48,64,64};
  for(unsigned i=0;i<sizeof(packets);i++) {
    atomic_store(&s_ep0_packet_bytes,packets[i]);
    assert(qualify_report(USB_UHF_REPORT_VENDOR)==ESP_OK);
    assert(s_control->num_bytes==8+(int)vendor_receive[i]);
    assert(((usb_setup_packet_t *)s_control->data_buffer)->wLength==34);
    assert(qualify_report(USB_UHF_REPORT_KEYBOARD)==ESP_OK);
    assert(s_control->num_bytes==72);
    assert(((usb_setup_packet_t *)s_control->data_buffer)->wLength==63);
  }
  unsigned before=control_submits;
  static const uint8_t invalid_packets[]={0,1,7,9,65,255};
  for(unsigned i=0;i<sizeof(invalid_packets);i++) {
    atomic_store(&s_ep0_packet_bytes,invalid_packets[i]);
    assert(qualify_report(USB_UHF_REPORT_VENDOR)==ESP_ERR_INVALID_RESPONSE);
  }
  atomic_store(&s_ep0_packet_bytes,64);
  for(unsigned kind=0;kind<USB_UHF_REPORT_COUNT;kind++) {
    uint16_t expected=s_interfaces[kind].descriptor_bytes;
    static const uint16_t invalid_lengths[]={0,1,33,64,255,UINT16_MAX};
    for(unsigned i=0;i<sizeof(invalid_lengths)/sizeof(invalid_lengths[0]);i++) {
      s_interfaces[kind].descriptor_bytes=invalid_lengths[i];
      assert(qualify_report(kind)==ESP_ERR_NOT_SUPPORTED);
    }
    s_interfaces[kind].descriptor_bytes=expected;
  }
  size_t capacity=s_control->data_buffer_size;
  s_control->data_buffer_size=71;
  assert(qualify_report(USB_UHF_REPORT_VENDOR)==ESP_ERR_INVALID_SIZE);
  assert(qualify_report(USB_UHF_REPORT_KEYBOARD)==ESP_ERR_INVALID_SIZE);
  s_control->data_buffer_size=capacity;
  assert(qualify_report(USB_UHF_REPORT_COUNT)==ESP_ERR_INVALID_ARG);
  assert(control_submits==before);
}
static void test_open_diagnostics(void) {
  for(unsigned failure=0;failure<2;failure++) {
    reset_fixture();
    assert(usb_uhf_start()==ESP_OK);
    usb_uhf_status_t status;
    usb_uhf_get_status(&status);
    assert(status.open_stage==USB_UHF_OPEN_WAIT&&status.new_devices==0);
    assert(status.descriptors_seen==0&&status.devices_seen==0&&status.open_error==ESP_OK);
    device_ep0_size=failure==0?0:64;
    corrupt_descriptor=failure==1;
    usb_host_client_event_msg_t event={.event=USB_HOST_CLIENT_EVENT_NEW_DEV,.new_dev={.address=1}};
    client_event(&event,NULL);
    esp_err_t expected=failure==0?ESP_ERR_INVALID_RESPONSE:ESP_ERR_NOT_SUPPORTED;
    assert(usb_uhf_poll()==expected);
    usb_uhf_get_status(&status);
    assert(status.new_devices==1&&status.devices_seen==1&&status.open_error==expected);
    assert(status.open_stage==(failure==0?USB_UHF_OPEN_DEVICE_DESCRIPTOR:USB_UHF_OPEN_REPORT_DESCRIPTOR));
    assert(status.open_interface==(failure==0?UHF_NO_INTERFACE:0));
    if(failure==0)assert(control_submits==0);
    assert(usb_uhf_stop()==ESP_ERR_NOT_FINISHED);
    handed_off=true;finish_worker();
    assert(usb_uhf_stop()==ESP_OK);
    usb_uhf_status_t retained;usb_uhf_get_status(&retained);
    assert(retained.open_error==status.open_error&&retained.open_stage==status.open_stage);
    assert(retained.open_stage_ms==status.open_stage_ms&&retained.new_devices==1);
  }
}
static void test_empty_host_shutdown(void) {
  reset_fixture();
  assert(usb_uhf_start()==ESP_OK&&s_device==NULL&&devices==0);
  assert(usb_uhf_stop()==ESP_ERR_NOT_FINISHED);
  assert(clients==0&&root_quiesced&&pending_flags==USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS);
  assert(s_queue&&freed==0&&queue_freed==0&&!atomic_load(&s_daemon_done));
  handed_off=true;
  unsigned calls_before=library_calls;
  assert(usb_uhf_stop()==ESP_ERR_NOT_FINISHED&&library_calls==calls_before&&freed==0);
  uninstall_failures=1;
  finish_worker();
  assert(uninstall_calls==2&&task_delays==1&&library_drains>=4&&pending_flags==0);
  assert(s_queue&&freed==0&&queue_freed==0);
  assert(usb_uhf_stop()==ESP_OK);
  assert(freed==allocated&&queue_freed==queue_allocated&&s_queue==NULL);
}
static void test_partial_startup(void) {
  for(unsigned stage=0;stage<4;stage++) {
    reset_fixture();
    queue_failure=stage==0;
    task_failure=stage==1;
    client_failure=stage==2;
    allocation_failure=stage==3?3:0;
    assert(usb_uhf_start()==ESP_ERR_NO_MEM);
    if(stage==1) {
      uninstall_failures=1;
      assert(usb_uhf_stop()==ESP_ERR_INVALID_STATE&&s_queue&&queue_freed==0);
      assert(!task_created&&uninstall_calls==1);
      assert(usb_uhf_stop()==ESP_OK&&uninstall_calls==2);
    } else if(task_created) {
      assert(usb_uhf_stop()==ESP_ERR_NOT_FINISHED&&s_queue&&freed==0);
      handed_off=true;
      finish_worker();
      assert(usb_uhf_stop()==ESP_OK);
    } else {
      assert(usb_uhf_stop()==ESP_OK);
    }
    assert(s_queue==NULL&&freed==allocated&&queue_freed==queue_allocated);
    assert(clients==0&&devices==0&&!s_has_host);
  }
}
static void test_malformed_config_lengths(void) {
  uint8_t malformed[sizeof(config_bytes)+1];
  /* Configuration, interface and HID prefixes each occupy nine wire bytes. */
  const unsigned first_child=9, first_endpoint=27;
  assert(sizeof(malformed)<256);
  memcpy(malformed,config_bytes,sizeof(config_bytes));
  malformed[sizeof(config_bytes)]=0xff;
  malformed[2]=(uint8_t)sizeof(malformed);
  malformed[3]=0;
  assert(qualify_config((const usb_config_desc_t *)malformed)==ESP_ERR_INVALID_RESPONSE);

  static const uint8_t child_lengths[]={0,1,(uint8_t)(sizeof(config_bytes)-9+1)};
  for(unsigned i=0;i<sizeof(child_lengths);i++) {
    memcpy(malformed,config_bytes,sizeof(config_bytes));
    malformed[first_child]=child_lengths[i];
    assert(qualify_config((const usb_config_desc_t *)malformed)==ESP_ERR_INVALID_RESPONSE);
  }
  memcpy(malformed,config_bytes,sizeof(config_bytes));
  assert(malformed[first_endpoint]==7 && malformed[first_endpoint+1]==5);
  malformed[first_endpoint]=6;
  assert(qualify_config((const usb_config_desc_t *)malformed)==ESP_ERR_INVALID_RESPONSE);

  /* Mutations never modify the shared valid fixture or leave parsing broken. */
  assert(qualify_config((const usb_config_desc_t *)config_bytes)==ESP_OK);
  assert(s_interfaces[USB_UHF_REPORT_VENDOR].is_present);
  assert(s_interfaces[USB_UHF_REPORT_KEYBOARD].is_present);
}

static void check_config_unchanged(uint8_t *bytes,size_t size,bool accepted) {
  uint8_t before[83];
  assert(size<=sizeof(before));memcpy(before,bytes,size);
  esp_err_t result=qualify_config((const usb_config_desc_t *)bytes);
  assert(accepted ? result==ESP_OK : result!=ESP_OK);
  assert(memcmp(before,bytes,size)==0);
}
static void check_captured_endpoints(void) {
  assert(s_interfaces[USB_UHF_REPORT_VENDOR].number==0);
  assert(s_interfaces[USB_UHF_REPORT_VENDOR].endpoint==0x82);
  assert(s_interfaces[USB_UHF_REPORT_VENDOR].output_endpoint==0x01);
  assert(s_interfaces[USB_UHF_REPORT_VENDOR].packet_bytes==64);
  assert(s_interfaces[USB_UHF_REPORT_KEYBOARD].number==1);
  assert(s_interfaces[USB_UHF_REPORT_KEYBOARD].endpoint==0x81);
  assert(s_interfaces[USB_UHF_REPORT_KEYBOARD].packet_bytes==8);
}
static void test_captured_a7_config(void) {
  uint8_t changed[83]={0};
  assert(sizeof(captured_a7_config)==82);
  atomic_store(&s_vid,0x03eb);atomic_store(&s_pid,0x2421);
  memcpy(changed,captured_a7_config,sizeof(captured_a7_config));
  check_config_unchanged(changed,82,true);check_captured_endpoints();
  unsigned rejected=0;
  for(unsigned byte=0;byte<66;byte++) {
    /* Changing wTotalLength can define a different valid layout or exceed this allocation. */
    if(byte==2 || byte==3) continue;
    memcpy(changed,captured_a7_config,sizeof(captured_a7_config));
    changed[byte]^=1;
    check_config_unchanged(changed,82,false);rejected++;
  }
  for(unsigned byte=66;byte<82;byte++) {
    memcpy(changed,captured_a7_config,sizeof(captured_a7_config));
    assert(changed[byte]==0);changed[byte]=1;
    check_config_unchanged(changed,82,false);rejected++;
  }
  static const uint16_t wrong_ids[][2]={{0x03ea,0x2421},{0x03eb,0x2420},{0,0}};
  for(unsigned id=0;id<sizeof(wrong_ids)/sizeof(wrong_ids[0]);id++) {
    atomic_store(&s_vid,wrong_ids[id][0]);atomic_store(&s_pid,wrong_ids[id][1]);
    memcpy(changed,captured_a7_config,sizeof(captured_a7_config));
    check_config_unchanged(changed,82,false);rejected++;
  }
  atomic_store(&s_vid,0x03eb);atomic_store(&s_pid,0x2421);
  for(unsigned total=81;total<=83;total+=2) {
    memcpy(changed,captured_a7_config,sizeof(captured_a7_config));
    changed[82]=0;changed[2]=(uint8_t)total;
    check_config_unchanged(changed,sizeof(changed),false);rejected++;
  }
  assert(rejected==85);
  uint8_t chain[66];memcpy(chain,captured_a7_config,sizeof(chain));chain[2]=sizeof(chain);
  check_config_unchanged(chain,sizeof(chain),true);check_captured_endpoints();
  assert(qualify_config((const usb_config_desc_t *)config_bytes)==ESP_OK);
}
static void test_captured_a7_poll(void) {
  reset_fixture();active_config=captured_a7_config;
  uint8_t before[82];memcpy(before,captured_a7_config,sizeof(before));
  assert(usb_uhf_start()==ESP_OK);
  usb_host_client_event_msg_t event={.event=USB_HOST_CLIENT_EVENT_NEW_DEV,.new_dev={.address=1}};
  client_event(&event,NULL);
  assert(usb_uhf_poll()==ESP_OK);check_captured_endpoints();
  usb_uhf_status_t status;usb_uhf_get_status(&status);
  assert(status.is_connected && status.open_stage==USB_UHF_OPEN_READY && status.open_error==ESP_OK);
  assert(control_submits==2 && status.ep0_packet_bytes==64);
  assert(memcmp(before,captured_a7_config,sizeof(before))==0);
  corrupt_descriptor=true;
  assert(qualify_report(USB_UHF_REPORT_VENDOR)==ESP_ERR_NOT_SUPPORTED);
  corrupt_descriptor=false;
  assert(usb_uhf_stop()==ESP_ERR_NOT_FINISHED);
  handed_off=true;finish_worker();assert(usb_uhf_stop()==ESP_OK);
  assert(freed==allocated && queue_freed==queue_allocated);
}

int main(void) {
  config_bytes[2]=sizeof(config_bytes);
  assert(qualify_config((const usb_config_desc_t *)config_bytes)==ESP_OK);
  test_malformed_config_lengths();
  test_captured_a7_config();
  assert(s_interfaces[USB_UHF_REPORT_VENDOR].number==0 && s_interfaces[USB_UHF_REPORT_KEYBOARD].number==1);
  config_bytes[sizeof(config_bytes)-3]=16;
  assert(qualify_config((const usb_config_desc_t *)config_bytes)==ESP_OK);
  assert(!s_interfaces[USB_UHF_REPORT_KEYBOARD].is_present);
  config_bytes[sizeof(config_bytes)-3]=8;
  assert(usb_uhf_start()==ESP_OK);
  usb_device_desc_t rejected={.idVendor=0x1234,.idProduct=0x5678};
  usb_device_desc_t accepted={.idVendor=USB_UHF_VID,.idProduct=USB_UHF_PID};
  assert(!allow_enumeration(&rejected,NULL)&&allow_enumeration(&accepted,NULL));
  usb_host_client_event_msg_t arrived={.event=USB_HOST_CLIENT_EVENT_NEW_DEV,.new_dev={.address=1}};
  client_event(&arrived,NULL);
  assert(usb_uhf_poll()==ESP_OK && atomic_load(&s_is_connected));
  usb_uhf_status_t status;usb_uhf_get_status(&status);
  assert(status.open_stage==USB_UHF_OPEN_READY&&status.open_stage_ms>0&&status.open_interface==UHF_NO_INTERFACE);
  assert(status.descriptors_seen==2&&status.descriptors_rejected==1&&status.new_devices==1&&status.devices_seen==1);
  assert(status.enumerated_vid==USB_UHF_VID&&status.enumerated_pid==USB_UHF_PID&&status.ep0_packet_bytes==64);
  assert(strcmp(usb_uhf_open_stage_name(status.open_stage),"ready")==0);
  assert(strcmp(usb_uhf_open_stage_name(USB_UHF_OPEN_COUNT),"unknown")==0);
  test_report_receive_lengths();
  assert(qualify_report(USB_UHF_REPORT_VENDOR)==ESP_OK);
  corrupt_descriptor=true;assert(qualify_report(USB_UHF_REPORT_VENDOR)==ESP_ERR_NOT_SUPPORTED);corrupt_descriptor=false;
  uint8_t command[9]={0x5a,0,1,2,0xff,0,0,0x88,0x5a};
  assert(usb_uhf_command(command,sizeof(command))==ESP_OK);
  assert(s_output->num_bytes==64 && memcmp(s_output->data_buffer,command,9)==0);
  for(unsigned i=9;i<64;i++)assert(s_output->data_buffer[i]==0);
  input(3,3);input(0,0);input(2,2);
  usb_uhf_report_t report;
  assert(usb_uhf_read(&report)&&report.bytes[0]==3);
  assert(usb_uhf_read(&report)&&report.bytes[0]==0);
  assert(usb_uhf_read(&report)&&report.bytes[0]==2);
  uint32_t generation=atomic_load(&s_generation);
  for(unsigned i=0;i<UHF_QUEUE_DEPTH+1;i++)input(0,i);
  assert(atomic_load(&s_dropped)==1 && atomic_load(&s_generation)>generation);
  assert(usb_uhf_read(&report)&&report.generation==atomic_load(&s_generation));
  s_transfers[0].transfer->status=1;
  completed(s_transfers[0].transfer);
  assert(atomic_load(&s_stream_error)==ESP_FAIL);
  usb_host_client_event_msg_t gone={.event=USB_HOST_CLIENT_EVENT_DEV_GONE,.dev_gone={.dev_hdl=s_device}};
  client_event(&gone,NULL);
  assert(atomic_load(&s_stream_error)==ESP_OK && !atomic_load(&s_is_connected));
  assert(usb_uhf_poll()==ESP_OK); /* Removal is reconnectable even when completion came first. */
  assert(usb_uhf_stop()==ESP_ERR_NOT_FINISHED && s_queue && freed==0);
  drain_transfers=true;close_result=ESP_FAIL;
  assert(usb_uhf_stop()==ESP_FAIL && s_queue && freed==0);
  close_result=ESP_OK;deregister_result=ESP_FAIL;
  assert(usb_uhf_stop()==ESP_FAIL && s_queue && freed==0);
  deregister_result=ESP_OK;
  assert(usb_uhf_stop()==ESP_ERR_NOT_FINISHED && s_queue && freed==0);
  handed_off=true;
  finish_worker();
  assert(usb_uhf_stop()==ESP_OK && !s_queue && freed==UHF_TRANSFERS+2);
  assert(usb_uhf_stop()==ESP_OK);
  test_empty_host_shutdown();
  test_partial_startup();
  test_open_diagnostics();
  test_captured_a7_poll();
  puts("UHF USB EP0 MPS vectors, exact descriptor lengths, retained open diagnostics, order, queue and teardown assertions passed");
  return 0;
}
