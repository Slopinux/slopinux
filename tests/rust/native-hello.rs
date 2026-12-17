use std::fs;
use std::thread;

fn main() {
    println!("native rustc: hello");
    let sum = thread::spawn(|| {
        let values: Vec<i32> = (0..100).collect();
        values.iter().sum::<i32>()
    })
    .join()
    .unwrap();
    assert_eq!(sum, 4950);
    println!("threads ok");
    let path = "/home/guest/tmp/std-file";
    fs::write(path, b"native std fs").unwrap();
    assert_eq!(fs::read(path).unwrap(), b"native std fs");
    fs::remove_file(path).unwrap();
    println!("fs ok");
}
