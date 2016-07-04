const fs = require("fs");
const child_process = require('child_process');

var serialportPath = null;
var files = [ "./serialport", "serialport.exe" ];
for(var i = 0; i < files.length; i++){
	try {
		fs.accessSync(files[i], fs.X_OK);
		serialportPath = files[i];
		console.log("Serialport backend is " + serialportPath);
		break;
	}catch(e){}
}

if(serialportPath == null){
	console.log("Warning: no serialport backend is available. USB tDisks can't be managed");
}

module.exports = {

	list: function(callback){
		//callback(null, [{ comName: "COM1", name: "COM1" }]);
		
		child_process.execFile(serialportPath, [ "list_serialports" ], { maxBuffer: 1024*1024*500 }, function(error, stdout, stderr){
			var ports = [];
			stdout.split("\n\n").forEach(function(port){
				if(port == "")return;

				port = port.split("\n");
				if(port.length != 2){
					console.log("Invalid serial port:");
					console.log(port);
					return;
				}

				ports.push({
					comName: port[0],
					name: port[1]
				});
			});

			callback(null, ports);
		});
	},

	SerialPort: function(comName){
		this.comName = comName;

		this.currentRequests = 0;

		var thisPtr = this;
		this.request = function(request, callback, timeout){
			if(timeout == null)timeout = 1000000;
			//callback(null, "\"" + request + "\"");
			//return;

			if(thisPtr.currentRequests != 0){
				setTimeout(function(){
					thisPtr.request(request, callback);
				}, 100);
				return;
			}

			thisPtr.currentRequests++;
			console.log("Sending " + request + " to serial port " + comName);

			try {
				var child = child_process.execFile(serialportPath, [ "--timeout="+timeout, "request", comName ], { maxBuffer: 1024*1024*500 }, function(error, stdout, stderr){
					if(stderr != "")console.log("Serial port error: " + stderr);
					console.log("Request " + request + " finished");
					callback(null, stdout);
					thisPtr.currentRequests--;
				});

				child.stdin.end(request);
			} catch (e) {
				console.log("Serial port error: " + e);
				console.log("Request " + request + " finished");
				callback(e, null);
				thisPtr.currentRequests--;
			}
		};
	}

};
