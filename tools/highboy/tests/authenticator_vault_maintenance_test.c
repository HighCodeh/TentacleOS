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


static void copy_file(const char *source,const char *destination){
 FILE *in=fopen(source,"rb"),*out=fopen(destination,"wb");assert(in&&out);uint8_t bytes[4096];size_t n;
 while((n=fread(bytes,1,sizeof(bytes),in))!=0)assert(fwrite(bytes,1,n,out)==n);
 assert(!ferror(in)&&fclose(in)==0&&fclose(out)==0);
}
static void remove_fixture_directory(const char *path){
 const char *names[]={"vault0.bin","vault1.bin","vault0.bin.tmp","vault1.bin.tmp"};char file[256];
 for(unsigned i=0;i<4;i++){snprintf(file,sizeof(file),"%s/%s",path,names[i]);assert(unlink(file)==0||errno==ENOENT);}
 assert(rmdir(path)==0||errno==ENOENT);
}
static void restore_fixture(void){
 const char *paths[]={AUTH_VAULT_DIRECTORY,AUTH_VAULT_DIRECTORY ".next",AUTH_VAULT_DIRECTORY ".previous",AUTH_VAULT_DIRECTORY ".deleted"};
 for(unsigned i=0;i<4;i++)remove_fixture_directory(paths[i]);
 assert(mkdir(AUTH_VAULT_DIRECTORY,0700)==0);
 copy_file(AUTH_VAULT_BACKUP_DIRECTORY "/original.bin",AUTH_VAULT_DIRECTORY "/vault0.bin");
}
static void records_equal(auth_vault_t *vault){
 auth_accounts_entry_t entry;assert(auth_accounts_next(vault,0,&entry)==ESP_OK&&!strcmp(entry.label,"alice"));
 for(uint32_t kind=AUTH_VAULT_KIND_FIDO_PIN;kind<=AUTH_VAULT_KIND_FIDO_COUNTER;kind++){
  auth_vault_item_t item={.kind=kind};assert(auth_vault_find(vault,&item)==ESP_OK&&item.size==4);
  uint8_t expected[]={0,42,(uint8_t)kind,255};assert(!memcmp(item.data,expected,4));
 }
}
static void maintenance_cases(void){
 assert(mkdir("maintenance",0700)==0&&chdir("maintenance")==0&&mkdir("card",0700)==0);
 auth_vault_t *vault=NULL;bool present=true;
 assert(auth_vault_probe(NULL)==ESP_ERR_INVALID_ARG);
 assert(auth_vault_probe(&present)==ESP_OK&&!present&&!leases);
 mounted=false;assert(auth_vault_probe(&present)==ESP_ERR_INVALID_STATE&&!present&&!leases);mounted=true;
 busy_card=true;assert(auth_vault_probe(&present)==ESP_ERR_INVALID_STATE&&!leases);busy_card=false;
 fail_stat=true;assert(auth_vault_probe(&present)==ESP_FAIL&&!present&&!leases);fail_stat=false;
 assert(auth_vault_open("original password",true,&vault)==ESP_OK);
 uint32_t id;assert(auth_accounts_add(vault,"otpauth://totp/alice?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ",&id)==ESP_OK);
 for(uint32_t kind=AUTH_VAULT_KIND_FIDO_PIN;kind<=AUTH_VAULT_KIND_FIDO_COUNTER;kind++){
  uint8_t data[]={0,42,(uint8_t)kind,255};auth_vault_item_t item={.kind=kind,.data=data,.size=4};assert(auth_vault_write(vault,&item)==ESP_OK);
 }
 assert(auth_vault_probe(&present)==ESP_OK&&present&&leases==1);
 for(const char **bad=(const char *[]){"", "../escape", "with space", "a/b", "file.bin", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",NULL};*bad;bad++)assert(auth_vault_backup(vault,*bad)==ESP_ERR_INVALID_ARG);
 assert(auth_vault_backup(vault,"original")==ESP_OK);
 assert(auth_vault_backup(vault,"original")==ESP_ERR_INVALID_STATE);
 fail_write=true;assert(auth_vault_backup(vault,"failed")!=ESP_OK);fail_write=false;records_equal(vault);
 for(unsigned allocation=1;allocation<=2;allocation++){
  allocations=0;fail_allocation=allocation;assert(auth_vault_change_password(vault,"replacement password",NULL)==ESP_ERR_NO_MEM);fail_allocation=0;records_equal(vault);
 }
 assert(auth_vault_change_password(vault,"short",NULL)==ESP_ERR_INVALID_ARG);
 mac_calls=checkpoint_calls=0;cancel_checkpoint=2;
 const auth_crypto_progress_t progress={.checkpoint=checkpoint,.context=&checkpoint_calls};
 assert(auth_vault_change_password(vault,"replacement password",&progress)==ESP_ERR_INVALID_STATE);cancel_checkpoint=0;records_equal(vault);
 fail_write=true;assert(auth_vault_change_password(vault,"replacement password",NULL)!=ESP_OK);fail_write=false;records_equal(vault);
 fs_calls=0;assert(auth_vault_change_password(vault,"replacement password",NULL)==ESP_OK);unsigned transitions=fs_calls;records_equal(vault);
 auth_vault_close(vault);assert(!leases);
 assert(auth_vault_open("original password",false,&vault)!=ESP_OK&&!vault);
 assert(auth_vault_open("replacement password",false,&vault)==ESP_OK);records_equal(vault);
 assert(auth_vault_erase(vault)==ESP_OK);auth_vault_close(vault);
 assert(auth_vault_probe(&present)==ESP_OK&&!present);
 assert(access(AUTH_VAULT_BACKUP_DIRECTORY "/original.bin",F_OK)==0);
 restore_fixture();assert(auth_vault_open("original password",false,&vault)==ESP_OK);records_equal(vault);auth_vault_close(vault);
 for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=transitions;cut++){
  restore_fixture();assert(auth_vault_open("original password",false,&vault)==ESP_OK);
  if(mode==0){fs_calls=0;fail_fs_call=cut;assert(auth_vault_change_password(vault,"replacement password",NULL)!=ESP_OK);fail_fs_call=0;auth_vault_close(vault);}
  else {pid_t child=fork();assert(child>=0);if(!child){fs_calls=0;crash_fs_call=cut;(void)auth_vault_change_password(vault,"replacement password",NULL);_exit(0);}int status;assert(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==77);auth_vault_close(vault);}
  if(auth_vault_open("original password",false,&vault)!=ESP_OK)assert(auth_vault_open("replacement password",false,&vault)==ESP_OK);
  records_equal(vault);auth_vault_close(vault);assert(!leases);
 }
 for(unsigned cut=1;cut<=17;cut++){
  restore_fixture();assert(auth_vault_open("original password",false,&vault)==ESP_OK);
  fs_calls=0;fail_fs_call=cut;esp_err_t result=auth_vault_erase(vault);fail_fs_call=0;
  if(result!=ESP_OK)assert(auth_vault_erase(vault)==ESP_OK);
  auth_vault_close(vault);assert(auth_vault_probe(&present)==ESP_OK&&!present&&!leases);
 }
 for(unsigned cut=1;cut<=16;cut++){
  restore_fixture();assert(auth_vault_open("original password",false,&vault)==ESP_OK);
  pid_t child=fork();assert(child>=0);if(!child){fs_calls=0;crash_fs_call=cut;(void)auth_vault_erase(vault);_exit(0);}int status;assert(waitpid(child,&status,0)==child&&WIFEXITED(status));auth_vault_close(vault);
  assert(auth_vault_open("original password",false,&vault)==ESP_ERR_NOT_FOUND&&!vault&&!leases);
 }
 restore_fixture();assert(auth_vault_open("original password",false,&vault)==ESP_OK);auth_vault_close(vault);
 assert(rename(AUTH_VAULT_DIRECTORY,AUTH_VAULT_DIRECTORY ".next")==0);
 assert(auth_vault_open("original password",true,&vault)==ESP_ERR_INVALID_STATE&&!vault);
 assert(access(AUTH_VAULT_DIRECTORY ".next/vault0.bin",F_OK)==0);
 assert(chdir("..")==0);
 printf("PASS: encrypted backup/restore of every record kind, password replacement, %u rename/unlink/rmdir failure and power-cut boundaries, deletion retries, allocation/cancellation and orphan refusal\n",2*transitions+33);
}
