#!/usr/bin/env python3
# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

"""Exercise C5 duplicate admission with the real WebUI queue consumers."""
import ast
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
fixture_file = ROOT / "tools/host_link/test_web_transport.py"
tree = ast.parse(fixture_file.read_text())
fixture = next(ast.literal_eval(n.value) for n in tree.body if isinstance(n, ast.Assign)
               and any(isinstance(t, ast.Name) and t.id == "fixture" for t in n.targets))
fixture = re.sub(r"^#define SPI_.*\n", "", fixture, flags=re.M)
fixture = re.sub(r"^typedef struct .* spi_host_web_\w+;\n", "", fixture, flags=re.M)
fixture = '#include "spi_protocol.h"\n' + fixture
web = (ROOT / "firmware_c5/components/Service/host_link/host_web.c").read_text()
bridge = (ROOT / "firmware_c5/components/Service/spi_bridge/spi_bridge.c").read_text()
def function(signature):
    start = web.index(signature)
    return web[start:web.index("\n}", start)+2]
macros = web[web.index("#define WEB_QUEUE_DEPTH"):web.index("extern const uint8_t")]
state = web[web.index("typedef struct {"):web.index("static bool take_lock(void);")]
classifier = bridge[bridge.index("typedef enum {\n  SPI_TRANSPORT_DROP"):bridge.index("static void bridge_task(void *pvParameters) {")]
functions = '\n'.join(function(n) for n in ["static bool take_lock(void) {", "static void disconnect_locked(void) {", "static void expire_locked(void) {", "esp_err_t host_web_status(", "esp_err_t host_web_push(", "esp_err_t host_web_pull(", "static bool trusted_origin(httpd_req_t *request) {", "static bool authorize_locked(httpd_req_t *request) {", "static esp_err_t send_response(httpd_req_t *request, const char *data, size_t length) {", "static esp_err_t reply(httpd_req_t *request, const char *status, const char *body) {", "static esp_err_t serve_asset(httpd_req_t *request) {"])
code = r"""
uint16_t esp_rom_crc16_le(uint16_t crc,const uint8_t *bytes,uint32_t length) {
 crc=(uint16_t)~crc;for(uint32_t i=0;i<length;i++){crc^=bytes[i];for(unsigned j=0;j<8;j++)crc=(uint16_t)((crc>>1)^((crc&1)?0x8408:0));}return(uint16_t)~crc;
}
static void request(uint8_t *packet,uint16_t op,uint32_t sequence,const void *data,uint8_t length){
 memset(packet,0,SPI_TRANSPORT_FRAME_SIZE);
 spi_header_t *h=(spi_header_t*)(packet+SPI_TRANSPORT_HEADER_SIZE);
 h->sync=SPI_SYNC_BYTE;h->type=SPI_TYPE_CMD;h->category=SPI_CMD_CAT(op);h->op=SPI_CMD_OP(op);h->length=length;
 if(length)memcpy((uint8_t*)h+sizeof(*h),data,length);
 spi_frame_seal(h,length);spi_transport_seal(packet,SPI_FRAME_SIZE,SPI_TRANSPORT_REQUEST,11,22,sequence);
}
int main(void){
 (void)serve_asset;(void)authorize_locked;(void)s_server;
 s_buffers=calloc(1,sizeof(*s_buffers));assert(s_buffers);s_lock=(void*)1;s_is_running=s_is_connected=true;s_session=9;
 now=1;s_last_http_us=s_last_bridge_us=now;
 uint8_t packet[SPI_TRANSPORT_FRAME_SIZE],cache[SPI_TRANSPORT_FRAME_SIZE],chunk[32];
 spi_transport_header_t header;spi_host_web_chunk_t part={9,0,1};memcpy(chunk,&part,sizeof(part));chunk[sizeof(part)]=42;
 request(packet,SPI_ID_HOST_WEB_TX,1,chunk,sizeof(part)+1);
 assert(transport_can_classify(packet,sizeof(packet),false));
 assert(transport_classify(packet,sizeof(packet),11,22,0,NULL,0,&header)==SPI_TRANSPORT_EXECUTE);
 assert(host_web_push(chunk,sizeof(part)+1)==ESP_OK&&s_output_count==1);memcpy(cache,packet,sizeof(cache));
 for(unsigned i=0;i<5;i++)assert(transport_classify(packet,sizeof(packet),11,22,1,cache,SPI_FRAME_SIZE,&header)==SPI_TRANSPORT_CACHED);
 assert(s_output_count==1&&s_buffers->output[0].data[0]==42);
 assert(transport_classify(packet,sizeof(packet),11,22,1,NULL,0,&header)==SPI_TRANSPORT_DROP);
 assert(transport_classify(packet,sizeof(packet),11,22,2,NULL,0,&header)==SPI_TRANSPORT_DROP);
 assert(transport_classify(packet,sizeof(packet),0,23,0,NULL,0,&header)==SPI_TRANSPORT_DROP);
 s_input_count=1;s_buffers->input[0].length=512;memset(s_buffers->input[0].data,99,512);
 uint32_t session=9;request(packet,SPI_ID_HOST_WEB_RX,2,&session,sizeof(session));
 assert(transport_classify(packet,sizeof(packet),11,22,1,cache,SPI_FRAME_SIZE,&header)==SPI_TRANSPORT_EXECUTE);
 uint8_t output[255],length;assert(host_web_pull(9,output,&length)==ESP_OK&&length==254);
 assert(s_buffers->input[0].offset==246);memcpy(cache,packet,sizeof(cache));
 for(unsigned i=0;i<5;i++)assert(transport_classify(packet,sizeof(packet),11,22,2,cache,SPI_FRAME_SIZE,&header)==SPI_TRANSPORT_CACHED);
 assert(s_buffers->input[0].offset==246&&s_input_count==1);
 assert(transport_classify(packet,sizeof(packet),11,22,2,NULL,0,&header)==SPI_TRANSPORT_DROP);
 assert(transport_classify(packet,sizeof(packet),0,23,0,NULL,0,&header)==SPI_TRANSPORT_DROP);
 disconnect_locked();
 assert(transport_classify(packet,sizeof(packet),11,22,2,cache,SPI_FRAME_SIZE,&header)==SPI_TRANSPORT_CACHED);
 assert(!s_is_connected&&s_input_count==0&&s_output_count==0);
 assert(host_web_pull(9,output,&length)==ESP_ERR_INVALID_STATE);
 free(s_buffers);return 0;
}
"""
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory);unit=path/'test.c'
    unit.write_text(web.split('#include')[0]+fixture+macros+state+functions+classifier+code)
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-I',str(ROOT/'tools/mqtt/fixtures'),
                    '-I',str(ROOT/'firmware_c5/components/Service/spi_bridge/include'),
                    str(unit),'-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test')],check=True)
print('WebUI TX/RX duplicate admission, cache loss, resync and cancellation passed')
