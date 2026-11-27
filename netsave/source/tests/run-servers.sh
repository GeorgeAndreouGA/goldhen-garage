#!/bin/bash
# Starts throwaway SMB, FTP, SFTP and NFS servers on 127.0.0.5 for bin/hosttest (Ubuntu 24.04, run as root).
# apt-get install -y samba openssh-server vsftpd nfs-ganesha nfs-ganesha-vfs rpcbind
set -e
id tester >/dev/null 2>&1 || useradd -m -s /bin/bash tester
echo 'tester:pw123' | chpasswd
mkdir -p /srv/smb /srv/pub /srv/nfs /run/samba /run/sshd /run/rpcbind /var/run/ganesha /var/run/vsftpd/empty
chown tester /srv/smb; chmod 777 /srv/pub /srv/nfs
cat > /etc/samba/smb-test.conf <<'CONF'
[global]
  workgroup = WORKGROUP
  netbios name = TESTNAS
  interfaces = lo
  server role = standalone server
  map to guest = Bad User
[backup]
  path = /srv/smb
  read only = no
  valid users = tester
[public]
  path = /srv/pub
  read only = no
  guest ok = yes
  force user = root
CONF
(echo pw123; echo pw123) | smbpasswd -c /etc/samba/smb-test.conf -s -a tester
setsid smbd -s /etc/samba/smb-test.conf -F --no-process-group > /tmp/smbd.out 2>&1 &
ssh-keygen -A >/dev/null
/usr/sbin/sshd -o ListenAddress=127.0.0.5 -o PasswordAuthentication=yes
cat > /etc/vsftpd-test.conf <<'CONF'
listen=YES
listen_address=127.0.0.5
local_enable=YES
write_enable=YES
anonymous_enable=NO
pasv_min_port=40000
pasv_max_port=40100
secure_chroot_dir=/var/run/vsftpd/empty
pam_service_name=vsftpd
seccomp_sandbox=NO
background=YES
CONF
vsftpd /etc/vsftpd-test.conf
setsid rpcbind -f -w > /tmp/rpcbind.out 2>&1 &
sleep 1
cat > /etc/ganesha/test.conf <<'CONF'
NFS_CORE_PARAM { Protocols = 3, 4; NFS_Port = 2049; Enable_NLM = false; Enable_RQUOTA = false; }
EXPORT {
  Export_Id = 1; Path = /srv/nfs; Pseudo = /srv/nfs; Access_Type = RW; Squash = No_Root_Squash;
  SecType = sys; Protocols = 3, 4; Transports = TCP; FSAL { Name = VFS; }
}
NFSV4 { Graceless = true; }
CONF
setsid ganesha.nfsd -F -f /etc/ganesha/test.conf -L /tmp/ganesha.log > /tmp/ganesha.out 2>&1 &
sleep 4
echo "Servers started. Run: NETSAVE_FAKE_NET=127.0.0.1/255.255.255.248 bin/hosttest"
