const electron = require("electron");
const app = electron.app;
const BrowserWindow = electron.BrowserWindow;
const protocol = electron.protocol;
const http = require("http");
const url = require("url");
const contentType = require("content-type");
const evilscan = require("evilscan");
const fs = require("fs");
const mime = require("mime-types");
const querystring = require("querystring");
const ip = require("ip");
const serialport = require("serialport");

const tDiskFakeName = "tdisk-host-fake-name";

let configWindow;
let mainWindow;

app.on('ready', function()
{
	createConfigWindow(function(configuration){
		console.log("Starting main window");
		setupTDiskProtocol(configuration);
		createTDiskWindow();
	});
});

app.on('window-all-closed', function () {
	app.quit();
});

var HttpHandler = function(hostname, port){
	this.hostname = hostname;
	this.port = port;
}

HttpHandler.prototype.send = function(request, callback){
	request.hostname = this.hostname;
	request.port = this.port;
	
	var request = http.request(request, function(response){
		var str = '';

		response.on('data', function (chunk) {
			str += chunk;
		});

		response.on('end', function () {
			var content = contentType.parse(request.res.headers["content-type"]);
			callback({ mimeType: content.type, data: str });
		});
	});
	
	request.on('error', function(error){
		console.log("Problem with request: " + error.message);
	});
	
	request.end();
}

HttpHandler.prototype.close = function(){
	//Dummy
}

var SerialHandler = function(port){
	this.port = port;
	this.open = false;
	this.openCallbacks = [];
	this.openError = null;
	this.pending = false;
	this.pendingCallbacks = [];
	this.fd = null;
	this.responseReceived = false;
	this.response = "";
	this.timeoutVar = null;
	this.responseReceivedCallback = null;
	this.endString = "<[[[[end-of-serial-request]]]]>\n";
	this.closed = false;

	var thisRef = this;
	if(this.port.startsWith("/dev")){
		try {
			fs.open(this.port, "r+", function(error, fd){
				if(error != null){
					thisRef.openError = error;
					return;
				}
				thisRef.fd = fd;

				var buffer = Buffer.alloc(1);
				var readloop = function(){
					if(thisRef.closed)return;
					fs.read(thisRef.fd, buffer, 0, 1, null, function(err, bytesRead, buffer){
						if(bytesRead != 0){
							console.log("Received data from " + thisRef.port);
							thisRef.response += buffer.toString();
							thisRef.responseReceived = true;
							if(thisRef.response.endsWith(thisRef.endString)){
								console.log("Juhuu");
								thisRef.response = thisRef.response.substring(0, thisRef.response.length-thisRef.endString.length);
								if(thisRef.responseReceivedCallback != null)thisRef.responseReceivedCallback();
							}
						}
						readloop();
					});
				}
				readloop();

				thisRef.open = true;
				thisRef.openCallbacks.forEach(function(callback){ callback(); });
			});
		} catch (error) {
			this.openError = error;

			this.open = true;
			this.openCallbacks.forEach(function(callback){ callback(); });
		}
	}else{
		this.fd = new serialport.SerialPort(this.port, {}, false);

		this.fd.open(function(error){
			thisRef.open = true;
			thisRef.openCallbacks.forEach(function(callback){ callback(); });

			if(error != null){
				thisRef.openError = error;
				return;
			}

			thisRef.fd.on('data', function(data){
				thisRef.responseReceived = true;
				thisRef.response += data;

				if(thisRef.response.endsWith(thisRef.endString)){
					thisRef.response = thisRef.response.substring(0, thisRef.response.length-thisRef.endString.length);
					if(thisRef.responseReceivedCallback != null)thisRef.responseReceivedCallback();
				}
			});
		});
	}
}

SerialHandler.prototype.send = function(request, callback, timeout){
	var thisRef = this;	

	if(!this.open){
		this.openCallbacks.push(function(){
			thisRef.send(request, callback, timeout);
		});
		return;
	}

	if(this.openError != null)callback(this.openError, null);

	if(this.pending){
		this.pendingCallbacks.push(function(){
			thisRef.send(request, callback, timeout);
		});
		return;
	}

	this.pending = true;
	this.responseReceived = false;
	this.response = "";

	if(timeout == null)timeout = 300000;

	var finishRequest = function(error){
		thisRef.timeoutVar = null;
		if(thisRef.responseReceived){
			callback(error, thisRef.response);
		}else{
			callback(error, null);
		}

		thisRef.pending = false;
		thisRef.pendingCallbacks.forEach(function(callback){ callback(); });
	};

	var requestAndEnd = request + this.endString;
	if(this.port.startsWith("/dev")){
		try {
			fs.write(this.fd, requestAndEnd, function(err, written, buffer){
				if(err != null)console.log("Error writing to " + thisRef.port + ": " + err);
				else console.log("Written to " + thisRef.port);
				thisRef.responseReceived = false;
				thisRef.response = "";
			});
		} catch (error) {
			callback(error, null)
		}
	}else{
		this.fd.write(requestAndEnd, function(err, bytesWritten) {
			if(err)console.log("Error: ", err.message);
		});
	}

	this.timeoutVar = setTimeout(function() {
		console.log("Timing out (" + thisRef.port + ") request: " + request);
		finishRequest("Timeout of " + timeout + " ms reached");
	}, timeout);

	this.responseReceivedCallback = function(){
		if(thisRef.timeoutVar != null){
			clearTimeout(thisRef.timeoutVar);
		}
		finishRequest(null);
	}
}

SerialHandler.prototype.close = function(){
	var thisRef = this;

	if(!this.open){
		this.openCallbacks.push(function(){
			thisRef.close();
		});
		return;
	}

	if(this.openError != null)return;

	if(this.pending){
		this.pendingCallbacks.push(function(){
			thisRef.close();
		});
		return;
	}

	this.closed = true;
	if(this.port.startsWith("/dev")){
		fs.close(this.fd);
	}else{
		this.fd.close();
	}
}

function setupTDiskProtocol(configuration){
	var handler;
	
	if(configuration.communication == "Network"){
		handler = new HttpHandler(configuration.ip, configuration.port);
	}else if(configuration.communication == "USB"){
		handler = new SerialHandler(configuration.port);
	}

	protocol.interceptStringProtocol('http', function(request, callback){
		var parsed = url.parse(request.url);
		if(parsed.hostname == tDiskFakeName){
			handler.send(parsed, callback);
		}else{
			var request = http.request(parsed, function(response){
				var str = '';

				response.on('data', function (chunk) {
					str += chunk;
				});

				response.on('end', function () {
					var content = contentType.parse(request.res.headers["content-type"]);
					callback({ mimeType: content.type, data: str });
				});
			});
			
			request.on('error', function(error){
				console.log("Problem with request: " + error.message);
			});
			
			request.end();
		}
	});
}

function createTDiskWindow(){
	mainWindow = new BrowserWindow({width: 800, height: 600});
	mainWindow.setMenuBarVisibility(false);
	mainWindow.loadURL("http://"+tDiskFakeName);
	mainWindow.on('closed', function () {
		mainWindow = null;
	});
}

function createConfigWindow(finishedCallback){
	protocol.registerStringProtocol('config', function(request, callback){
		var parsed = url.parse(request.url);
		if(parsed.path.startsWith("/request")){
			var query;
			if(parsed.query instanceof Object)query = parsed.query;
			else query = querystring.parse(parsed.query);
			console.log(query);
			switch(query["type"]){
			case "find_tdisks":
				findTDisks(function(tdisks){
					callback({ data: JSON.stringify(tdisks) });
				});
				break;
			case "tdisk_selected":
				finishedCallback({
					communication: query.communication,
					hostname: query.name,
					ip: query.ip,
					port: query.port
				});
				callback({ data: "" });
				configWindow.close();
				break;
			default:
				callback({ data: "Unknown query " + query["type"] });
				break;
			}
		}else{
			file = __dirname + '/resources/config' + parsed.path;
			fs.readFile(file, "utf8", function(error, data){
				if(error != null)console.log(error);
				callback({ mimeType: mime.lookup(file), data: data });
			});
		}
	});

	configWindow = new BrowserWindow({width: 800, height: 600});
	configWindow.setMenuBarVisibility(false);
	configWindow.loadURL("config://cfg/index.html");
	configWindow.on('closed', function () {
		configWindow = null;
	});
}

function findTDisks(callback){
	var tdisks = [];
	var baseAddress = ip.mask(ip.address(), '255.255.255.0');
	
	var options = {
		target: baseAddress+"/24",
		port: "80,8080",
		status: "O"
	};
	 
	var scanner = new evilscan(options);
	 
	scanner.on('result',function(data) {
		var request = http.request({
			host: data.ip,
			port: data.port,
			path: "/request/control/get_tdisk_name"
		}, function(response){
			var name = '';

			response.on('data', function (chunk) {
				name += chunk;
			});

			response.on('end', function () {
				if(response.statusCode == 200){
					tdisks.push({
						communication: "Network",
						port: data.port,
						ip: data.ip,
						name: JSON.parse(name)
					});
				}
			});
		}).end();
	});

	var missing = 1;
	var decrementMissing = function(){
		missing--;
		if(missing == 0)
			callback(tdisks);
	}
	 
	scanner.on('error',function(error) {
		console.log(error);
	});
	 
	scanner.on('done',function() {
		decrementMissing();
	});

	scanner.run();

	serialport.list(function(error, ports){
		if(error != null)console.log("Error listing serial ports: "+error);
		missing += ports.length;
		console.log(ports.length + " serial ports");
		ports.forEach(function(p){
			var port = new SerialHandler(p.comName);
			port.send("/request/control/get_tdisk_name", function(error, response) {
				if(error != null)console.log("Error writing to " + p.comName + ": " + error);
				//if(response != null){
					try {
						response = JSON.parse(response);
					} catch (error) {}
					tdisks.push({
						communication: "USB",
						port: p.name,
						ip: p.name,
						name: response
					});
				//}
				decrementMissing();
				port.close();
			}, 5000);
		});
	});
}
